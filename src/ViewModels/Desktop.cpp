#include "ViewModels/Desktop.h"
#include <sunfleck/dock.hpp>
#include <shlwapi.h>
#include "App/Resources.h"
#include <format>
#include <map>

static Args pages = {"containers", "images", "volumes", "networks", "appLogs", "settings", "projects"};
static Args modes = {"system", "light", "dark"};
Desktop::Desktop(App &a, bool h) : app(a), test(h)
{
    wchar_t path[32768]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", path, 32768);
    settings = fs::path(path) / L"WslcDesktop.Sunfleck" / L"settings.json";
    if (!test)
    {
        std::ifstream input(settings);
        if (input)
        {
            auto j = Json::parse(input, nullptr, false);
            if (j.is_object())
                config = j;
        }
    }
}
Desktop::~Desktop()
{
    for (auto &j : jobs)
        j.worker.request_stop();
    jobs.clear();
}
void Desktop::background(std::function<void(Stop)> work, Line fail, std::stop_source *source)
{
    auto done = std::make_shared<std::atomic_bool>(false);
    std::jthread task([this, done, work, fail](Stop stop) {
        try
        {
            work(stop);
        }
        catch (const std::exception &ex)
        {
            try
            {
                post([this, fail, msg = S(ex.what())] {
                    if (fail)
                        fail(msg);
                    else
                        problem(msg);
                });
            }
            catch (...)
            {
            }
        }
        *done = true;
    });
    if (source)
    {
        source->request_stop();
        *source = task.get_stop_source();
    }
    jobs.push_back({done, std::move(task)});
}
void Desktop::save()
{
    if (test)
        return;
    if (hwnd && IsWindow(hwnd))
    {
        WINDOWPLACEMENT p{sizeof(p)};
        if (GetWindowPlacement(hwnd, &p))
        {
            auto r = p.rcNormalPosition;
            config["rect"] = {r.left, r.top, r.right, r.bottom};
        }
    }
    fs::create_directories(settings.parent_path());
    std::ofstream f(settings);
    f << config.dump(2);
}
void Desktop::init()
{
    auto onSearch = [this](ViewState::Text &query, auto refresh) {
        searchSubscriptions.push_back(query.subscribePropertyChanged(
            [this, refresh](std::string_view) { post(refresh); }));
    };
    onSearch(view.resourceSearch, [this] {
        if (kind < 4)
            display();
    });
    onSearch(view.projectSearch, [this] { projectRows(); });
    onSearch(view.applicationLogSearch, [this] {
        if (kind == 4)
            renderLog();
    });
    auto searchDetails = [this] {
        if (!tab.empty() && tab != "stats")
            tickView();
    };
    onSearch(view.detailSearch, searchDetails);
    onSearch(view.filePreviewSearch, searchDetails);

    for (auto id : {"cpuChart", "memChart"})
        node(id).setStretch(UI_STRETCH_FILL);
    for (auto id : {"licenseSummary",
                    "sunfleckLicense", "jsonLicense", "yamlLicense", "archiveLicense", "zlibLicense"})
        ui_host_set_text_selectable(node(id).nativeHandle(), 1);
    node("fileGrid")
        .setDropHandler(
            UI_DROP_FILES,
            [](ui_node *, const ui_drop_data *data, void *ctx) -> int {
                auto &d = *static_cast<Desktop *>(ctx);
                if (d.modal() || d.tab != "files" || d.reading || d.folder.snapshot || d.folder.id.empty())
                    return 0;
                try
                {
                    std::vector<fs::path> paths;
                    for (unsigned i = 0; i < data->count; ++i)
                        paths.emplace_back(wide(data->paths[i]));
                    d.transfer(paths, true);
                    return 1;
                }
                catch (...)
                {
                    return 0;
                }
            },
            this);
    // Entries from one directory share a prefix, so comparing paths orders them by name.
    fileView.setSort([](const FileEntry &a, const FileEntry &b) {
        const bool directory = a.type == "dir";
        return directory == (b.type == "dir") ? a.path < b.path : directory;
    });
    initGrids();
    translate();
    view.appVersion = "app v" WSLC_DESKTOP_VERSION;
    notice(t("ready"));
    cli.log.append("[INFO]   WSLC Desktop   ·   " + t("ready"));
    if (!test)
    {
        background([this](Stop s) {
            auto v = cli.run({"--version"}, s).checked();
            post([this, v] {
                view.engineVersion = trim(v);
                cli.log.append("[INFO]   " + t("engine") + "   ·   " + trim(v));
            });
        });
        refresh();
    }
}

void Desktop::appearance(bool dark)
{
    darkUI = dark;
    auto color = [&](const char *key, uint32_t light, uint32_t night) {
        ui_binding_value value{};
        value.kind = UI_VALUE_COLOR;
        const auto rgb = dark ? night : light;
        value.integer = 0xff000000u | rgb;
        app.setResource(key, value);
        return rgb;
    };
    color("RowNormal", 0xf7f9fb, 0x2d2d2d);
    color("RowHover", 0xe1effe, 0x374656);
    color("RowSelected", 0xcde6ff, 0x274969);
    color("RowSelectedHover", 0xb8dbff, 0x315d82);
    color("RowInactive", 0xffefce, 0x44351f);
    color("RowInactiveHover", 0xffe4ae, 0x513d23);
    color("RowAccent", 0x0f60aa, 0x90caff);
    color("FileIcon", 0x196baf, 0x91caff);
    color("FolderIcon", 0xb76c00, 0xffce68);
    const auto surface = color("CardFill", 0xffffff, 0x292b2e);
    color("CardBorder", 0xdfe3e8, 0x3d4146);
    const auto resultSurface = color("PanelFill", 0xf3f6fa, 0x1e2024);
    const auto line = color("PanelBorder", 0xd2dae3, 0x46515e);
    color("MetricFill", 0xf7f9fc, 0x21252b);
    color("MetricBorder", 0xdfe6ef, 0x41464d);
    color("SecondaryText", 0x50647a, 0xb5c5d9);
    color("CpuText", 0x0d60b3, 0x79c1ff);
    color("MemoryText", 0x00786b, 0x51d9c3);
    color("GridBorder", 0xe4e8ed, 0x41464d);
    const auto heading = color("GridHeading", 0xedf2f8, 0x353b43);
    color("GridRule", 0xc3cfdd, 0x586779);
    color("SplitterGrip", 0xaebaca, 0x738295);
    statusColors();
    // Grids and scroll views stop the SDK's parent geometry lookup. Use the
    // containing card's uniform inset as the common radius for its panel group.
    auto panels = [&](const char *card, std::initializer_list<const char *> children) {
        auto outer = node(card);
        const double radius = outer.propertyValue(UI_PROPERTY_CORNER_RADIUS).geometry[0];
        const double padding = outer.propertyValue(UI_PROPERTY_PADDING).number;
        const double stroke = outer.propertyValue(UI_PROPERTY_BORDER_THICKNESS).geometry[0];
        const double inner = sunfleck::resolve_corner_radius(radius, 0, padding + stroke, UI_CORNER_ADAPTIVE);
        const double corners[]{inner, inner, inner, inner};
        ui_binding_value value{};
        value.kind = UI_VALUE_CORNER_RADIUS;
        value.geometry = corners;
        for (auto id : children)
            node(id).setPropertyValue(UI_PROPERTY_CORNER_RADIUS, value);
    };
    panels("top", {"mainFrame"});
    panels("detail", {"fileFrame", "transfers", "cpuCard", "memCard", "netCard", "diskCard", "pidCard"});
    panels("projectCard", {"projectFrame", "projectInfoBox"});
    panels("options", {"licensePanel", "logPanel"});
    for (auto id : resultIds)
    {
        auto result = node(id).nativeHandle();
        std::string_view name(id);
        uint32_t fill = name == "output" || name == "preview" || name == "cmd" ? surface : resultSurface;
        ui_node_set_theme_color(result, UI_THEME_CONTROL, fill);
        ui_node_set_theme_color(result, UI_THEME_DIVIDER, fill);
    }
    for (auto id : gridIds)
        sunfleck::detail::check(ui_node_set_theme_color(node(id).nativeHandle(), UI_THEME_CONTROL, heading));
    for (auto id : {"cp_start", "cp_stop", "cp_restart", "cp_pull", "cp_build", "cp_down", "cp_logs",
                    "cp_validate", "cp_override", "cp_forget", "cp_copy", "profileInput", "projectSearch"})
    {
        auto control = node(id).nativeHandle();
        ui_node_set_theme_color(control, UI_THEME_DIVIDER, line);
        ui_node_set_theme_color(control, UI_THEME_CONTROL, dark ? 0x30353b : 0xf4f6f9);
        if (S(id) == "cp_down")
            ui_node_set_theme_color(control, UI_THEME_TEXT, dark ? 0xff9999 : 0xb63339);
    }
    for (auto &id : iconButtons)
    {
        bool primary = id == "primary" || id == "collapse" || id == "upload" || id == "refresh";
        bool nav = std::ranges::find(pages, id) != pages.end();
        auto button = node(id);
        auto tint = [&](ui_theme_color token, uint32_t color) {
            sunfleck::detail::check(ui_node_set_theme_color(button.nativeHandle(), token, color));
        };
        tint(UI_THEME_DIVIDER, nav ? surface : line);
        tint(UI_THEME_CONTROL, nav ? surface : (dark ? 0x30353b : 0xf4f6f9));
        if (!primary)
            tint(UI_THEME_TEXT, dark ? 0xe3eaf4 : 0x243447);
        glyphColor(id, true);
    }
    for (auto id : {"filter", "path", "find", "previewFind", "prune", "all", "pause", "timestamps", "copy",
                    "copyPreview", "logSearch", "logErrors", "logClear", "modalCancel", "modalRename",
                    "modalSkip", "followApp", "followContainer", "followProject", "copyStats"})
        sunfleck::detail::check(
            ui_node_set_theme_color(node(id).nativeHandle(), UI_THEME_DIVIDER, dark ? 0x667382 : 0xbfcbd7));
}
void Desktop::glyphColor(const S &id, bool enabled)
{
    bool primary = id == "primary" || id == "collapse" || id == "upload" || id == "refresh";
    uint32_t tint = darkUI ? 0x9aceff : 0x165e97;
    if (primary)
        tint = darkUI ? 0x102537 : 0xffffff;
    if (id == "remove" || id == "kill")
        tint = darkUI ? 0xff9999 : 0xb63339;
    if (id == "start")
        tint = darkUI ? 0x80d6ac : 0x13734b;
    if (!enabled)
        tint = darkUI ? 0x777f8a : 0x98a3ae;
    ui_binding_value v{};
    v.kind = UI_VALUE_COLOR;
    v.integer = 0xff000000u | tint;
    node(id + "Glyph").setPropertyValue(UI_PROPERTY_FOREGROUND, v);
    if (std::ranges::find(pages, id) == pages.end())
        ui_node_set_theme_color(node(id).nativeHandle(), UI_THEME_DIVIDER,
                                enabled ? (darkUI ? 0x46515e : 0xd2dae3) : (darkUI ? 0x929ea9 : 0x7a8792));
}

void Desktop::translate()
{
    bool zh = config.value("zh", PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE);
    lang = Json::parse(embeddedText(zh ? L"ZH_CN" : L"EN_US"));
    DWORD light = 1, size = 4;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    int theme = config.value("theme", 0);
    const bool dark = theme == 2 || (!theme && !light);
    sunfleck::loadTheme(app, std::format(
        "<Theme Base='Fluent2' Compact='true' Dark='{}'><Resource Key='window_padding' Value='0'/></Theme>", dark));
    auto caption = [this](const S &key, const S &text) {
        ui_binding_value resource{};
        resource.kind = UI_VALUE_STRING;
        resource.string = text.c_str();
        app.setResource(key.c_str(), resource);
    };
    for (const auto &[key, value] : lang.items())
    {
        const auto &text = value.get_ref<const S &>();
        caption("Text_" + key, text);
        if (iconButtons.contains(key))
            caption("Icon_" + key, iconCaption(text));
    }
    for (S key : {"overview", "logs", "files", "stats", "inspect"})
        caption("Tab_" + key, iconCaption("  " + t(key)));
    appearance(dark);
    view.okCaption = t(form.empty() ? "ok" : form);
    node("followApp").setValue(followApp);
    node("followContainer").setValue(followContainer);
    node("followProject").setValue(followProject);
    view.languageCaption = zh ? "简体中文" : "English";
    view.themeCaption = t(modes.at(theme));
    view.refreshInterval = std::to_string(config.value("interval", 5));
    view.autoCaption = config.value("auto", true) ? "✓  " + t("auto") : "○  " + t("auto");
    view.hint = t("note") + "     8080:80/tcp ; 9000:90    ·    KEY=VALUE    ·    data:/data";
    layout();
    display();
    fileRows();
    if (kind == 6)
        projectRows();
    if (tab == "stats")
        renderStats();
}
int Desktop::boundedHeight(int value) const
{
    // Leave room for the toolbars, one complete data row and the selection count.
    const int available = std::max(148, clientHeight - 370);
    const int minimum = tab == "files" ? (panel ? 364 : 246) : 148;
    return std::clamp(value, std::min(minimum, available), available);
}

void Desktop::arrangeWorkspace()
{
    const bool split = !tab.empty() && !maximized;
    const double size = split ? boundedHeight(detailHeight) : 0;
    if (tab == "stats")
        node("statsContent").setHeight(std::max(210., maximized ? clientHeight - 228. : size - 68.));
    splitterBounds.reset();
    node("workspace")
        .setGridTracks({{maximized ? UI_GRID_PIXELS : UI_GRID_STAR, maximized ? 0. : 1.},
                        {UI_GRID_PIXELS, split ? 8. : 0.},
                        {maximized ? UI_GRID_STAR : UI_GRID_PIXELS, maximized ? 1. : size}},
                       {{UI_GRID_STAR, 1}});
}

void Desktop::layout()
{
    bool compactNav = config.value("collapsed", false), normal = form.empty(), showDetails = !tab.empty(),
         file = tab == "files", has = resourceTable().current() != nullptr;
    node("shell").setGridTracks({{UI_GRID_STAR, 1}},
                                {{UI_GRID_PIXELS, compactNav ? 66. : 176.}, {UI_GRID_STAR, 1}});
    for (auto id : pages)
    {
        node(id).setValue(id == pages[kind]);
        if (id != "settings" && id != "appLogs")
            node(id + "Box").setWidth(compactNav ? 48 : 158);
        node(id + "Glyph").setWidth(compactNav ? 48 : 38);
    }
    node("collapseGlyph").setWidth(compactNav ? 48 : 38);
    view.collapseCaption = iconCaption(compactNav ? "" : "  WSLC Desktop");
    view.containersCaption = iconCaption(compactNav ? "" : "  " + t("containers"));
    view.imagesCaption = iconCaption(compactNav ? "" : "  " + t("images"));
    view.volumesCaption = iconCaption(compactNav ? "" : "  " + t("volumes"));
    view.networksCaption = iconCaption(compactNav ? "" : "  " + t("networks"));
    view.appLogsCaption = iconCaption(compactNav ? "" : "  " + t("appLogs"));
    view.settingsCaption = iconCaption(compactNav ? "" : "  " + t("settings"));
    view.projectsCaption = iconCaption(compactNav ? "" : "  " + t("projects"));
    view.windowTitle = t(normal ? pages[kind] : form) + (showDetails && has ? "   /   " + resourceTable().current()->name : "");
    view.resourceWorkspaceVisibility = visibility(normal && kind < 4);
    view.containersVisibility = visibility(kind == 0);
    view.imagesVisibility = visibility(kind == 1);
    view.volumeGridVisibility = visibility(kind == 2);
    view.networkGridVisibility = visibility(kind == 3);
    view.preferencesPageVisibility = visibility(normal && (kind == 4 || kind == 5));
    view.projectsPageVisibility = visibility(normal && kind == 6);
    view.preferencesVisibility = visibility(kind == 5);
    view.runtimeLogViewVisibility = visibility(kind == 4);
    view.licensesVisibility = visibility(kind == 5 && licensesOpen);
    node("licenses").setValue(licensesOpen);
    view.licenseChevron = licensesOpen ? "\ue70e" : "\ue70d";
    view.actionFormVisibility = visibility(!normal);
    view.headerActionsVisibility = visibility(normal && kind != 5);
    view.primaryCaption = iconCaption(kind == 4 ? t("copy") : t(kind == 0 ? "run" : kind == 1 ? "pull" : "create"));
    view.primaryGlyph = kind == 4 ? "\ue8c8" : kind == 1 ? "\ue896" : "\ue710";
    view.maxGlyph = maximized ? "\ue73f" : "\ue740";
    if (kind == 6)
        projectLayout();
    else
        commands.refreshAvailability();
    view.cancelOperationVisibility = visibility(actions);
    view.startAndPruneVisibility = visibility(kind < 2);
    view.startCaption = iconCaption(t(kind == 1 ? "run" : "start"));
    view.allCaption = (config.value("all", true) ? "✓  " : "○  ") + t("all");
    view.resourceDetailsVisibility = visibility(showDetails);
    view.resourceListVisibility = visibility(!maximized);
    view.detailsSplitterVisibility = visibility(showDetails && !maximized);
    if (dragging && (!normal || !showDetails || maximized))
        endResize();
    arrangeWorkspace();
    for (auto id : {"overview", "logs", "files", "stats", "raw"})
    {
        node(id).setValue(tab == id);
    }
    view.detailViewerVisibility = visibility(!file && tab != "stats");
    view.statsPanelVisibility = visibility(tab == "stats");
    view.fileBrowserVisibility = visibility(file);
    view.logControlsVisibility = visibility(tab == "logs");
    view.pauseCaption = t(logging ? "pause" : "resume");
    view.timestampsCaption = (timeLog ? "✓ " : "") + t("timestamps");
    view.transferListVisibility = visibility(panel);
    view.filePreviewVisibility = visibility(previewOpen);
    node("fileBody")
        .setGridTracks(
            {{UI_GRID_STAR, 1}},
            {{UI_GRID_STAR, 1}, {UI_GRID_PIXELS, previewOpen ? config.value("previewWidth", 360.) : 0.}});
    node("hidden").setValue(config.value("hidden", true));
    node("jobs").setValue(panel);
    const auto count = resourceTable().rows.empty() ? t("empty") : std::to_string(resourceCount) + " " + t("items");
    view.resourceCountText = count + "     ·     " + t("selected") + " " + std::to_string(resourceTable().selection.size());
}

void Desktop::refresh(bool force, int page)
{
    if (page < 0)
        page = kind;
    if (page == 6)
    {
        if (!actions)
            notice(t("ready"));
        if (!readingProjects && !actions)
            loadProjects(config.value("compose", Json::array()));
        refresh(force, 0);
        return;
    }
    if (test && page < 4)
        return;
    if (page >= 4)
    {
        if (page == 4)
        {
            renderLog();
        }
        return;
    }
    auto &state = coordinators[page];
    if (!state.request(force))
        return;
    if (force && kind == page)
        notice(t("loading"));
    auto finish = [this, page, token = state.epoch](Rows rows, S errorMessage) {
        auto &state = coordinators[page];
        if (!state.complete(token))
        {
            refresh(true, page);
            return;
        }
        if (!errorMessage.empty())
        {
            if (page == kind || (kind == 6 && page == 0))
            {
                notice(t("stale") + " · " + error(errorMessage), true);
            }
            return;
        }
        cache[page] = std::move(rows);
        if (kind == 6 && page == 0)
            projectRows();
        if (kind == page)
        {
            display();
            if (!actions && !noticeFailed)
                notice(t("ready") + "   ·   " + stamp() + "     " +
                       std::to_string(std::ranges::count_if(cache[0], [](auto &r) { return r.running; })) +
                       " " + t("running"));
        }
    };
    background(
        [this, page, finish](Stop s) {
            auto data = query(cli, page, s);
            post([finish, data = std::move(data)]() mutable { finish(std::move(data), ""); });
        },
        [finish](S err) { finish({}, err); });
}
static bool contains(S s, S q)
{
    return q.empty() || StrStrIW(wide(s).c_str(), wide(q).c_str());
}
void Desktop::display()
{
    if (kind >= 4)
        return;
    Rows rows;
    auto old = resourceTable().current();
    S previous = resourceTable().focus;
    bool running = old && old->running;
    for (auto r : cache[kind])
    {
        if (kind == 0 && !r.running && !config.value("all", true))
            continue;
        if (!contains(r.name + " " + r.key + " " + field(r.raw, "Image") + " " +
                          compose::label(r, compose::projectKey),
                      view.resourceSearch.value()))
            continue;
        if (!kind && r.running && stats.contains(r.key))
        {
            auto &j = stats[r.key];
            auto &container = std::get<ContainerRow>(r.data);
            container.cpu = field(j, "CPUPerc");
            container.memory = field(j, "MemUsage");
        }
        rows.push_back(std::move(r));
    }
    resourceCount = rows.size();
    if (kind == 0)
    {
        std::map<S, Rows> groups;
        Rows standalone;
        for (auto &r : rows)
        {
            auto name = compose::label(r, compose::projectKey);
            if (name.empty())
                standalone.push_back(std::move(r));
            else
                groups[name].push_back(std::move(r));
        }
        rows.clear();
        for (auto &[name, children] : groups)
        {
            S count = std::to_string(std::ranges::count_if(children, [](auto &c) { return c.running; })) +
                      " / " + std::to_string(children.size());
            rows.push_back({"group:" + name, "", name, ContainerRow{name, "Compose", count}});
            for (auto &child : children)
            {
                std::get<ContainerRow>(child.data).depth = 1;
                rows.push_back(std::move(child));
            }
        }
        for (auto &r : standalone)
            rows.push_back(std::move(r));
    }
    resourceTable().update(std::move(rows));
    updateGridWidths();
    auto current = resourceTable().current();
    if (!current && !tab.empty())
        detail("");
    else if (current && (previous != resourceTable().focus || current->running != running) && !tab.empty())
        detail(tab);
    else if (current && tab == "overview")
    {
        output = current->raw.dump(2);
        tickView();
    }
    layout();
}
void Desktop::mutate(std::vector<Args> cmds, int page)
{
    if (actions || cmds.empty())
        return;
    actions = true;
    notice(t("busy"));
    layout();
    auto finish = [this, page](S failures) {
        actions = false;
        layout();
        refresh(true, page);
        if (page != kind && kind < 4)
            refresh();
        if (!failures.empty())
        {
            problem(failures);
        }
    };
    background(
        [this, cmds, finish](Stop s) {
            S failures;
            for (auto &args : cmds)
            {
                checkStop(s);
                auto r = cli.run(args, s, 0);
                if (r.code)
                {
                    failures += args.front() + " " + args[1] + (args.size() == 3 ? " " + args.back() : "") +
                                " [" + std::to_string(r.code) + "] ";
                    if (args[1] != "run" && args[1] != "create")
                        failures += trim(r.err + r.out).substr(0, 500);
                    failures += "\n";
                }
            }
            post([finish, failures] { finish(failures); });
        },
        finish, &actionRead);
}
void Desktop::enterForm(S name)
{
    form = name;
    const bool run = name == "run";
    auto fields = std::make_shared<ActionDraft>();
    fields->invalid = t("invalid");
    auto row = resourceTable().current();
    fields->setTarget(run && kind == 1 && row ? row->target : "");
    draft = std::move(fields);
    view.targetLabel = t(run || name == "pull" ? "image" : name == "tag" ? "target" : "name");
    view.runFieldsVisibility = visibility(run);
    view.rmCaption = "○  " + t("rm");
    view.okCaption = t(name);
    view.commandPreview = "";
    layout();
}
void Desktop::select(bool file, S key, bool ctrl, bool twice, bool menu)
{
    if (!file && kind == 0 && key.starts_with("group:"))
    {
        if (view.resourceSearch.value().empty())
            containers.toggleBranch(node("containerGrid"), key);
        return;
    }
    Table &table = file ? files : resourceTable();
    if (!menu || !table.selection.containsKey(key))
        table.select(key, ctrl);
    else
        table.focus = key;
    auto row = table.current();
    if (!row)
    {
        if (!file)
            detail("");
        layout();
        return;
    }
    if (file)
    {
        if (files.focus != previewKey)
        {
            ++previewId;
            previewRead.request_stop();
            previewOpen = false;
        }
        view.fileInfo = t("selected") + " " + std::to_string(table.selection.size()) + "   ·   " + row->key;
        layout();
        if (twice)
            openFile();
    }
    else
        detail(twice && kind == 0 ? "files" : tab.empty() ? "overview" : tab);
    if (menu)
    {
        Args options = file        ? Args{"open", "download", "copyName", "copyPath", "reload"}
                       : kind == 0 ? Args{"overview", "files", "logs", "stats",   "inspect",
                                          "terminal", "start", "stop", "restart", "remove"}
                       : kind == 1 ? Args{"inspect", "start", "tag", "remove"}
                                   : Args{"inspect", "remove"};
        Args labels;
        for (auto &s : options)
            labels.push_back(t(s == "start" && kind == 1 ? "run" : s));
        int i = popup(hwnd, labels);
        if (i >= 0)
            action(options[i]);
    }
}
void Desktop::action(S id)
{
    if (modal())
        return;
    if (id == "followApp" || id == "followContainer" || id == "followProject")
    {
        auto &follow = id == "followApp" ? followApp : id == "followProject" ? followProject : followContainer;
        follow = !follow;
        node(id).setValue(follow);
        followLogs();
        return;
    }
    if (kind == 4 && (id == "logClear" || id == "logErrors"))
    {
        if (id == "logClear")
            cli.log.clear();
        else
            logErrors = !logErrors;
        renderLog();
        return;
    }
    if (auto it = std::ranges::find(pages, id); it != pages.end())
    {
        if (projectJob == "logs")
            actionRead.request_stop();
        detail("");
        form.clear();
        draft = nullptr;
        resourceTable().update({});
        kind = int(it - pages.begin());
        licensesOpen = false;
        view.resourceSearch = "";
        layout();
        display();
        if (kind == 6 && !projectOutput.empty())
        {
            projectRows();
            refresh(true, 0);
        }
        else
            refresh();
        return;
    }
    if (id == "collapse")
    {
        config["collapsed"] = !config.value("collapsed", false);
        updateGridWidths();
        layout();
        return;
    }
    if (id == "refresh")
    {
        refresh();
        return;
    }
    if (id == "abort")
    {
        actionRead.request_stop();
        return;
    }
    if (kind == 6 && (id == "primary" || id.starts_with("cp_")))
    {
        projectAction(id == "primary" ? "import" : id.substr(3));
        return;
    }
    if (id == "all")
    {
        config["all"] = !config.value("all", true);
        display();
        return;
    }
    if (id == "licenses")
    {
        if (!licensesOpen && view.licenseSummary.value().empty())
        {
            view.licenseSummary = S(embeddedText(L"THIRD_PARTY"));
            view.sunfleckLicense = S(embeddedText(L"SUNFLECK_MIT"));
            view.jsonLicense = S(embeddedText(L"JSON_MIT"));
            view.yamlLicense = S(embeddedText(L"YAML_MIT"));
            view.archiveLicense = S(embeddedText(L"ARCHIVE_COPY"));
            view.zlibLicense = S(embeddedText(L"ZLIB_COPY"));
        }
        licensesOpen = !licensesOpen;
        layout();
        return;
    }
    if (id == "language" || id == "theme" || id == "auto" || id == "save")
    {
        if (id == "language")
            config["zh"] = t("files") != "文件";
        if (id == "theme")
            config["theme"] = (config.value("theme", 0) + 1) % 3;
        if (id == "auto")
            config["auto"] = !config.value("auto", true);
        if (id == "save")
            config["interval"] = std::clamp(std::stoi(view.refreshInterval.value()), 2, 300);
        translate();
        save();
        notice(t("completed"));
        return;
    }
    auto row = resourceTable().current();
    if (id == "primary")
    {
        if (kind == 4)
        {
            clipboard(hwnd, view.applicationLogText.value());
            return;
        }
        enterForm(kind == 0 ? "run" : kind == 1 ? "pull" : "create");
        return;
    }
    if (id == "tag" || (id == "start" && kind == 1))
    {
        if (row)
            enterForm(id == "tag" ? "tag" : "run");
        return;
    }
    if (id == "dismiss")
    {
        form.clear();
        draft = nullptr;
        layout();
        return;
    }
    if (id == "rm" && draft.value())
    {
        auto &removeAfter = draft.value()->removeAfter;
        removeAfter = !removeAfter;
        view.rmCaption = (removeAfter ? "✓  " : "○  ") + t("rm");
        return;
    }
    if (id == "ok" || id == "create")
    {
        if (actions || !draft.value())
            return;
        if (draft.value()->hasErrors())
            throw std::runtime_error("@invalid");
        const S target = trim(draft.value()->target);
        Args a;
        int dest = kind;
        if (form == "run")
        {
            a = runArgs(*draft.value(), id == "create");
            dest = 0;
        }
        else if (form == "tag")
        {
            if (!row)
                throw std::runtime_error("@select");
            a = {"image", "tag", row->target, target};
        }
        else
            a = {resources[kind], form, target};
        form.clear();
        draft = nullptr;
        layout();
        mutate({a}, dest);
        return;
    }
    if (id == "prune" && kind < 2)
    {
        confirm(t("confirm"), t(kind ? "unusedPrune" : "stoppedPrune"), t("prune"), [this, page = kind] {
            Args a{resources[page], "prune", "--force"};
            if (page)
                a.push_back("--all");
            mutate({a}, page);
        });
        return;
    }
    if (id == "close")
    {
        if (kind == 5 && licensesOpen)
        {
            licensesOpen = false;
            layout();
            return;
        }
        detail("");
        return;
    }
    if (id == "max")
    {
        maximized = !maximized;
        layout();
        followLogs();
        return;
    }
    if (id == "copy")
    {
        clipboard(hwnd, view.detailText.value());
        return;
    }
    if (id == "copyStats")
    {
        clipboard(hwnd, output);
        return;
    }
    if (id == "pause")
    {
        if (logging)
        {
            logging = false;
            detailRead.request_stop();
            layout();
        }
        else
            detail("logs");
        return;
    }
    if (id == "timestamps")
    {
        timeLog = !timeLog;
        detail("logs");
        return;
    }
    if (id == "overview" || id == "raw" || id == "inspect" || id == "files" || id == "stats" || id == "logs")
    {
        if (row)
            detail(id == "inspect" ? "raw" : id);
        return;
    }
    if (id == "terminal")
    {
        if (row && row->running)
            cli.terminal(row->target);
        else
            notice(t("stop"));
        return;
    }
    if (id == "start" || id == "stop" || id == "restart" || id == "kill" || id == "remove")
    {
        std::vector<Args> batch;
        S summary = t(id) + "?\n";
        for (auto &r : resourceTable().rows)
            if (!r.target.empty() && resourceTable().selection.containsKey(r.key))
            {
                batch.push_back({resources[kind], id, r.target});
                summary += "\n" + r.name;
            }
        if (!batch.empty() && (id == "remove" || id == "kill"))
            confirm(t("confirm"), summary, t(id), [this, batch, page = kind] { mutate(batch, page); });
        else
            mutate(std::move(batch), kind);
        return;
    }
    if (id == "back" && !back.empty())
        navigate(back.back(), false, -1);
    if (id == "forward" && !forward.empty())
        navigate(forward.back(), false, 1);
    if (id == "up")
        navigate(parent(folder.path));
    if (id == "go")
        navigate(view.filePath.value());
    if (id == "reload")
        navigate(folder.path.empty() ? "/" : folder.path, true);
    if (id == "crumb")
    {
        Args parents = {"/"};
        S p = "/";
        for (auto n : split(folder.path, '/'))
            parents.push_back(p = join(p, n));
        int i = popup(hwnd, parents);
        if (i >= 0)
            navigate(parents[i]);
    }
    if (id == "open")
        openFile();
    if (id == "hidden")
    {
        config["hidden"] = !config.value("hidden", true);
        fileRows();
    }
    if (id == "jobs")
    {
        panel = !panel;
        if (panel)
            taskText();
    }
    if (id == "closeTransfers")
        panel = false;
    if (id == "clearTransfers" && !sending && pending.empty())
    {
        clearTransferRecords();
        taskText();
        panel = false;
    }
    if (id == "hidePreview")
        previewOpen = false;
    if (id == "expandPreview")
        config["previewWidth"] =
            config.value("previewWidth", 360.) >= 540 ? 280. : config.value("previewWidth", 360.) + 90;
    if (id == "copyPreview")
        clipboard(hwnd, view.filePreviewText.value());
    if (id == "copyName" || id == "copyPath")
    {
        S value;
        for (auto &f : files.rows)
            if (files.selection.containsKey(f.key))
                value += (id == "copyName" ? f.name : f.key) + "\r\n";
        clipboard(hwnd, value);
    }
    if (id == "upload" || id == "uploadDir" || id == "download")
    {
        bool upload = id != "download";
        auto paths = pick(hwnd, id != "upload", id == "upload",
                          config.value(upload ? "uploadDir" : "downloadDir", ""));
        if (!paths.empty())
            transfer(paths, upload);
    }
    if (id == "cancel" || id == "cancelAll")
    {
        if (id == "cancelAll")
            pending.clear();
        if (sending)
            transferRead.request_stop();
        else
        {
            directoryRead.request_stop();
            previewRead.request_stop();
        }
    }
    if (id == "retry" && !sending)
    {
        policy[0].reset();
        policy[1].reset();
        pending.swap(failed);
        total = (int)pending.size();
        success = 0;
        pump();
    }
    if (id == "openDir" && !transferDownloadDir.empty())
        ShellExecuteW(hwnd, L"open", transferDownloadDir.c_str(), nullptr, nullptr, SW_SHOW);
    layout();
}
