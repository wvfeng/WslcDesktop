#include "ViewModels/Desktop.h"
#include <format>
#include <shlwapi.h>
namespace
{
void show(sunfleck::Node node, bool visible)
{
    ui_binding_value value{};
    value.kind = UI_VALUE_ENUM;
    value.integer = visibility(visible);
    node.setPropertyValue(UI_PROPERTY_VISIBILITY, value);
}

void trimLog(S &text)
{
    if (text.size() > 512 * 1024)
        text.erase(0, text.find('\n', text.size() - 400000) + 1);
}
} // namespace

void Desktop::layoutDetails()
{
    if (tab.empty())
        return;

    // Use the regular command state and focus handling. The underline is
    // decorative so it neither intercepts input nor shifts the tab's text.
    const auto *row = resourceTable().current();
    node("detailName").setText(row ? row->name.c_str() : "");
    const uint32_t surface = darkUI ? 0x292b2e : 0xffffff;
    const uint32_t label = darkUI ? 0xe3eaf4 : 0x243447;
    const uint32_t accent = darkUI ? 0x90caff : 0x0f60aa;
    for (const S id : {"overview", "logs", "files", "stats", "raw"})
    {
        const bool active = tab == id;
        auto button = node(id);
        button.setValue(active);
        for (auto token : {UI_THEME_DIVIDER, UI_THEME_CONTROL, UI_THEME_SELECTED})
            sunfleck::detail::check(ui_node_set_theme_color(button.nativeHandle(), token, surface));
        sunfleck::detail::check(ui_node_set_theme_color(button.nativeHandle(), UI_THEME_TEXT,
                                                        active ? accent : label));
        show(node(id + "Line"), active);
    }
    show(node("showJson"), tab == "overview" && kind == 0);
    node("showJson").setValue(overviewJson);
    node("timestamps").setValue(timeLog);
    if (tab == "files")
        node("snapshotMode").setText(folder.snapshot ? t("snapshot").c_str() : "");
}

S Desktop::overviewText(const Row &row) const
{
    const auto *container = std::get_if<ContainerRow>(&row.data);
    if (!container || overviewJson)
        return row.raw.dump(2);

    // Only use fields from the list response. Inspect remains a separate,
    // on-demand request and the original list JSON stays available for copying.
    S text;
    auto add = [&](const S &label, const S &value) {
        text += std::format("{:<12}{}\n", label, value.empty() ? "—" : value);
    };
    add(t("name"), row.name);
    add(t("image"), container->image);
    add(t("status"), container->status);
    add(t("portsLabel"), container->ports);
    add(t("created"), container->created);
    add("ID", row.key);
    if (auto project = compose::label(row, compose::projectKey); !project.empty())
        add(t("projects"), project);
    return text;
}

bool Desktop::resultHasFocus()
{
    if (modal())
        return false;
    auto focus = node("shell").logicalFocus().nativeHandle();
    return focus && std::ranges::any_of(resultIds, [&](auto id) { return focus == node(id).nativeHandle(); });
}
// A burst of lines should never enqueue one App::post per line (SDK queue limit 1024).
void Desktop::LogBuffer::push(S line)
{
    // A container can write arbitrary bytes. Keep ordinary log lines intact.
    // NUL would truncate both the displayed text and a text search.
    const auto size = static_cast<int>(line.size());
    if (line.find('\0') != S::npos || (size && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                                                    line.data(), size, nullptr, 0)))
    {
        std::wstring decoded(line.size(), L'\0');
        decoded.resize(MultiByteToWideChar(CP_UTF8, 0, line.data(), size, decoded.data(), size));
        std::replace(decoded.begin(), decoded.end(), L'\0', L'\u2400');
        line = utf8(decoded);
    }
    std::lock_guard lock(mutex);
    pending += line;
    pending += '\n';
    trimLog(pending);
}
bool Desktop::LogBuffer::drain(S &output)
{
    S batch;
    {
        std::lock_guard lock(mutex);
        batch.swap(pending);
    }
    if (batch.empty())
        return false;
    output += batch;
    trimLog(output);
    return true;
}
static S filtered(const S &s, const S &term)
{
    if (term.empty())
        return s;
    S result, line;
    std::istringstream in(s);
    auto needle = wide(term);
    while (getline(in, line))
        if (StrStrIW(wide(line).c_str(), needle.c_str()))
            result += line + "\n";
    return result;
}
void Desktop::followLogs()
{
    // ScrollView clamps the requested offset during layout.
    constexpr int end = 100000000;
    if (kind == 4 && followApp)
        node("appLogScroll").scrollTo(0, end);
    if (tab == "logs" && followContainer)
        node("containerScroll").scrollTo(0, end);
    if (kind == 6 && projectJob == "logs" && followProject)
        node("projectScroll").scrollTo(0, end);
}
void Desktop::renderLog()
{
    runtimeLogVersion = cli.log.version;
    node("logErrors").setValue(logErrors);
    auto lines = cli.log.snapshot();
    if (logErrors)
        lines = filtered(lines, "[ERROR]");
    view.applicationLogText = filtered(lines, view.applicationLogSearch.value());
    followLogs();
}
void Desktop::tickView()
{
    if (tab == "files")
    {
        view.filePreviewText = filtered(previewText, view.filePreviewSearch.value());
    }
    else
    {
        view.detailText = filtered(output, view.detailSearch.value());
    }
    if (tab == "logs")
        followLogs();
}
void Desktop::detail(S name)
{
    auto row = resourceTable().current();
    if (!folder.id.empty() && (name.empty() || kind != 0 || !row || row->target != folder.id ||
                               row->running != folderRunning))
        resetFolder();
    if (name == "files" && tab == name && (reading || fileTargetReady()))
    {
        // Clicking the active tab or its container is not a refresh.
        layout();
        return;
    }
    tab = name;
    auto token = ++details;
    logging = false;
    logBuffer.reset();
    detailRead.request_stop();
    previewRead.request_stop();
    ++previewId;
    previewOpen = false;
    if (tab.empty())
        maximized = false;
    if (tab == "files" && row)
    {
        deferStatsUntil = Clock::now() + 2s;
        const S path = folder.path.empty() ? "/" : folder.path;
        view.filePath = path;
        if (needsFolderRefresh(Clock::now()))
            navigate(path, folderLoaded == Clock::time_point{});
        else
            layout();
        return;
    }
    layout();
    if (tab.empty() || !row)
        return;
    auto id = row->target;
    node("containerScroll").scrollTo(0, 0);
    view.detailSearch = "";
    output = t("loading");
    tickView();
    if (tab == "overview")
    {
        output = overviewText(*row);
        tickView();
        return;
    }
    if (tab == "stats")
    {
        renderStats();
        nextStats = {};
        return;
    }
    auto fail = [this, token](S e) {
        if (details == token)
        {
            output = error(e);
            tickView();
        }
    };
    if (tab == "raw")
    {
        background(
            [this, token, id, page = kind](Stop stop) {
                auto result = pretty(cli.run({resources[page], "inspect", id}, stop).checked());
                post([this, token, result] {
                    if (details == token)
                    {
                        output = result;
                        tickView();
                    }
                });
            },
            fail, &detailRead);
    }
    else if (tab == "logs")
    {
        Args a = {"logs", "--tail", "500"};
        if (row->running)
            a.push_back("--follow");
        if (timeLog)
            a.push_back("--timestamps");
        a.push_back(id);
        logging = true;
        logBuffer = std::make_shared<LogBuffer>();
        output = "";
        tickView();
        layout();
        background(
            [this, buffer = logBuffer, a](Stop stop) {
                cli.run(a, stop, 0, [buffer](S line) { buffer->push(std::move(line)); }).checked();
            },
            [this, token](S e) {
                if (details == token && logging)
                {
                    logBuffer->drain(output);
                    output += error(e);
                    tickView();
                }
            },
            &detailRead);
    }
}
void Desktop::statsTick()
{
    statsPending = true;
    background(
        [this](Stop stop) {
            std::map<S, Json> map;
            for (auto &line : split(cli.run({"stats", "--no-trunc", "--format", "json"}, stop).checked()))
            {
                auto j = Json::parse(line);
                map[field(j, "ID")] = j;
            }
            post([this, map = std::move(map)]() mutable {
                statsPending = false;
                stats = std::move(map);
                sampledAt = stamp();
                std::erase_if(history, [&](const auto &entry) {
                    return !stats.contains(entry.first.substr(0, entry.first.find('/')));
                });
                for (auto &[key, j] : stats)
                    for (S metric : {"CPUPerc", "MemPerc"})
                    {
                        auto &samples = history[key + "/" + metric];
                        double value = atof(field(j, metric).c_str());
                        samples.push_back(std::isfinite(value) && value >= 0 ? value : 0.);
                        if (samples.size() > 60)
                            samples.pop_front();
                    }
                if (kind == 0)
                    display();
                if (tab == "stats")
                    renderStats();
            });
        },
        [this](S e) {
            statsPending = false;
            if (tab == "stats")
                notice(error(e), true);
        });
}
bool Desktop::statsDue(Clock::time_point now) const
{
    if (statsPending || now < nextStats)
        return false;
    // WSLC can block exec behind an in-flight stats request. Keep explicit
    // statistics responsive and resume background sampling after file activity.
    return tab == "stats" || (!reading && !sending && now >= deferStatsUntil);
}

void Desktop::tick()
{
    std::erase_if(jobs, [](auto &j) { return j.done->load(); });
    auto now = Clock::now();
    if (now < nextTick)
        return;
    nextTick = now + 150ms;
    if (kind == 4 && runtimeLogVersion != cli.log.version)
        renderLog();
    if (form == "run")
    {
        try
        {
            view.commandPreview = "wslc " + utf8(command(runArgs(*draft.value(), false, true)));
        }
        catch (std::exception &e)
        {
            view.commandPreview = error(e.what());
        }
    }
    bool logDirty = logging && logBuffer && logBuffer->drain(output);
    if (logDirty && !tab.empty() && tab != "stats")
        tickView();
    if (test)
        return;
    bool active = std::ranges::any_of(cache[0], [](auto &row) { return row.running; });
    bool enabled = config.value("auto", true);
    if ((!enabled || !active) && watching)
        eventRead.request_stop();
    if (active && enabled && !watching && now >= nextEvents)
    {
        watching = true;
        background(
            [this](Stop stop) {
                cli.run({"events"}, stop, 0, [this](S) {
                    if (!eventsQueued->exchange(true))
                        post([this] { nextRefresh = Clock::now() + 200ms; });
                });
                post([this] {
                    watching = false;
                    nextEvents = Clock::now() + 15s;
                });
            },
            [this](S) {
                watching = false;
                nextEvents = Clock::now() + 15s;
            },
            &eventRead);
    }
    if (enabled && now >= nextRefresh && !test)
    {
        *eventsQueued = false;
        nextRefresh = now + (active ? std::chrono::seconds(config.value("interval", 5)) : 45s);
        if (active || vmActive())
        {
            refresh(false, 0);
            if (kind > 0 && kind < 4)
                refresh(false);
        }
    }
    // Leave a short window for the first user action after the list appears.
    if (active && enabled && tab != "stats" && nextStats == Clock::time_point{})
        nextStats = now + 1s;
    if (kind == 0 && active && statsDue(now) && (enabled || tab == "stats") &&
        !IsIconic(hwnd))
    {
        nextStats = now + (tab == "stats" ? 2s : 5s);
        statsTick();
    }
}
