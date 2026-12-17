#include "ViewModels/Desktop.h"
#include <shlwapi.h>
namespace
{
void trimLog(S &text)
{
    if (text.size() > 512 * 1024)
        text.erase(0, text.find('\n', text.size() - 400000) + 1);
}
} // namespace

void Desktop::setResult(const S &id, S value)
{
    // TextArea has a fixed desired height. Size the scrollable content with a matching TextBlock.
    text(id + "Measure", value);
    text(id, std::move(value));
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
    // ScrollView clamps the requested offset to its new extent during layout.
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
    logSearch = node("logSearch").text();
    node("logErrors").setValue(logErrors);
    auto lines = cli.log.snapshot();
    if (logErrors)
        lines = filtered(lines, "[ERROR]");
    setResult("runtimeLog", filtered(lines, logSearch));
    followLogs();
}
void Desktop::tickView()
{
    findText = node("find").text();
    previewSearch = node("previewFind").text();
    if (tab == "files")
        setResult("preview", filtered(previewText, previewSearch));
    else
        setResult("output", filtered(output, findText));
    if (tab == "logs")
        followLogs();
}
void Desktop::detail(S name)
{
    tab = name;
    auto token = ++details;
    logging = false;
    logBuffer.reset();
    detailRead.request_stop();
    directoryRead.request_stop();
    previewRead.request_stop();
    ++navigation;
    ++previewId;
    folder = {};
    std::erase_if(failed, [](auto &task) { return bool(task.snapshot); });
    back.clear();
    forward.clear();
    files.update({});
    reading = previewOpen = false;
    if (tab.empty())
        maximized = false;
    layout();
    auto row = list.current();
    if (tab.empty() || !row)
        return;
    auto id = row->target;
    node("containerScroll").scrollTo(0, 0);
    text("find", "");
    output = t("loading");
    tickView();
    if (tab == "files")
    {
        text("path", "/");
        navigate("/");
        return;
    }
    if (tab == "overview")
    {
        output = row->raw.dump(2);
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
void Desktop::tick()
{
    std::erase_if(jobs, [](auto &j) { return j.done->load(); });
    auto now = Clock::now();
    if (now < nextTick)
        return;
    nextTick = now + 150ms;
    if (kind == 4 && (runtimeLogVersion != cli.log.version || logSearch != node("logSearch").text()))
        renderLog();
    if (form == "run")
    {
        try
        {
            text("cmd", "wslc " + utf8(command(runArgs(inputs(), false, true))));
        }
        catch (std::exception &e)
        {
            text("cmd", error(e.what()));
        }
    }
    if (kind < 4 && filter != node("filter").text())
    {
        filter = node("filter").text();
        display();
    }
    if (kind == 6 && projectSearch != node("projectSearch").text())
    {
        projectSearch = node("projectSearch").text();
        projectRows();
    }
    bool logDirty = logging && logBuffer && logBuffer->drain(output);
    if (!tab.empty() && tab != "stats" &&
        (logDirty || node("find").text() != findText || node("previewFind").text() != previewSearch))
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
    if (kind == 0 && active && !statsPending && now >= nextStats && (enabled || tab == "stats") &&
        !IsIconic(hwnd))
    {
        nextStats = now + (tab == "stats" ? 2s : 5s);
        statsTick();
    }
}
