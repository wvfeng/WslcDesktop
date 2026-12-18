#include "ViewModels/Desktop.h"
#include <sunfleck/dock.hpp>
#include <shlwapi.h>
#include "App/Resources.h"
#include <format>
#include <map>

static bool numericSize(const Row &row)
{
    return row.raw.contains("dir") && row.cells.size() > 2 && !row.cells[2].empty();
}

static bool sameBinding(const Row &a, const Row &b)
{
    return a.key == b.key && a.cells.size() == b.cells.size() && numericSize(a) == numericSize(b) &&
           field(a.raw, "glyph") == field(b.raw, "glyph");
}

Table::RowModel::RowModel(App &app, const Row &row) : cells(row.cells), model(app)
{
    model.property("mark", [] { return S{}; });
    for (size_t i = 0; i < cells.size(); ++i)
        if (i == 2 && numericSize(row))
            model.property("c2", [this] { return int64_t(std::stoll(cells[2])); });
        else
            model.property(("c" + std::to_string(i)).c_str(), [this, i] { return cells[i]; });
    if (row.raw.contains("glyph"))
        model.property("symbol", [glyph = field(row.raw, "glyph")] { return glyph; });
}

void Table::RowModel::update(const Row &row)
{
    for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i] != row.cells[i])
        {
            cells[i] = row.cells[i];
            model.notify("c" + std::to_string(i));
        }
}

void Table::reconcile(const Rows &next)
{
    // Match each old binding at most once. Moving a range preserves its SDK item identities.
    std::multimap<std::string_view, size_t> available;
    for (size_t i = 0; i < rows.size(); ++i)
        available.emplace(rows[i].key, i);
    std::vector<RowModel *> target(next.size());
    for (size_t i = 0; i < next.size(); ++i)
    {
        auto it = available.find(next[i].key);
        if (it != available.end() && sameBinding(rows[it->second], next[i]))
        {
            target[i] = models[it->second].get();
            available.erase(it);
        }
    }

    // Build the requested prefix, batching adjacent inserts and moves. Unmatched rows end up last.
    for (size_t i = 0; i < next.size();)
    {
        if (target[i])
        {
            size_t from = i;
            while (models[from].get() != target[i])
                ++from;
            size_t count = 1;
            while (i + count < next.size() && from + count < models.size() &&
                   models[from + count].get() == target[i + count])
                ++count;
            if (from != i)
            {
                source.moveItems(uint32_t(from), uint32_t(count), uint32_t(i));
                std::rotate(models.begin() + i, models.begin() + from, models.begin() + from + count);
            }
            i += count;
            continue;
        }
        const auto start = i;
        std::vector<std::unique_ptr<RowModel>> added;
        std::vector<const char *> labels;
        std::vector<ui_model *> contexts;
        while (i < next.size() && !target[i])
        {
            added.push_back(std::make_unique<RowModel>(app, next[i]));
            labels.push_back(next[i].key.c_str());
            contexts.push_back(added.back()->model.nativeHandle());
            ++i;
        }
        source.spliceModels(uint32_t(start), 0, labels, contexts);
        models.insert(models.begin() + start, std::make_move_iterator(added.begin()),
                      std::make_move_iterator(added.end()));
    }
    if (models.size() > next.size())
    {
        source.spliceModels(uint32_t(next.size()), uint32_t(models.size() - next.size()), {}, {});
        // The SDK still owns visual bindings until the App::post dispatch has finished.
        while (models.size() > next.size())
        {
            retired.push_back(std::move(models.back()));
            models.pop_back();
        }
    }
}

void Table::update(Rows next)
{
    if (!std::ranges::equal(rows, next, sameBinding))
    {
        reconcile(next);
        std::erase_if(picked,
                      [&](const S &key) { return std::ranges::find(next, key, &Row::key) == next.end(); });
        if (!picked.contains(focus))
            focus = picked.empty() ? "" : *picked.begin();
    }
    for (size_t i = 0; i < next.size(); ++i)
        models[i]->update(next[i]);
    rows.swap(next);
}
void Table::select(S key, bool add)
{
    if (!add)
        picked.clear();
    if (!picked.erase(key))
    {
        picked.insert(key);
        focus = key;
    }
    else
        focus = picked.empty() ? "" : *picked.begin();
}
Row *Table::current()
{
    for (auto &r : rows)
        if (r.key == focus)
            return &r;
    return nullptr;
}
static Args pages = {"containers", "images", "volumes", "networks", "appLogs", "settings", "projects"};
static Args modes = {"system", "light", "dark"};
Desktop::Desktop(App &a, bool h) : app(a), test(h), list(a), files(a), projectTable(a)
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
    view.resourceSearch.onEdit([this] {
        post([this] {
            if (kind < 4)
            {
                display();
            }
        });
    });
    view.projectSearch.onEdit([this] { post([this] { projectRows(); }); });
    view.applicationLogSearch.onEdit([this] {
        post([this] {
            if (kind == 4)
            {
                renderLog();
            }
        });
    });
    auto searchDetails = [this] {
        post([this] {
            if (!tab.empty() && tab != "stats")
            {
                tickView();
            }
        });
    };
    view.detailSearch.onEdit(searchDetails);
    view.filePreviewSearch.onEdit(searchDetails);

    for (auto id : {"cpuChart", "memChart"})
        node(id).setStretch(UI_STRETCH_FILL);
    for (auto id : {"main", "fileGrid", "projectGrid"})
        node(id).setPointerHandler(
            UI_POINTER_MOVE, UI_EVENT_PREVIEW,
            [](ui_node *, ui_node *source, ui_pointer_action, ui_event_phase, int32_t, int32_t, void *ctx) {
                auto &vm = *static_cast<Desktop *>(ctx);
                uint64_t item = 0;
                vm.hoverRow = 0;
                if (ui_node_get_item_identity(source, &item) == UI_OK && item)
                    ui_node_get_debug_id(source, &vm.hoverRow);
                return 0;
            },
            this);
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
    translate();
    view.appVersion.set("app v" WSLC_DESKTOP_VERSION);
    notice(t("ready"));
    cli.log.append("[INFO]   WSLC Desktop   ·   " + t("ready"));
    if (!test)
    {
        background([this](Stop s) {
            auto v = cli.run({"--version"}, s).checked();
            post([this, v] {
                view.engineVersion.set(trim(v));
                cli.log.append("[INFO]   " + t("engine") + "   ·   " + trim(v));
            });
        });
        refresh();
    }
}

void Desktop::appearance(bool dark)
{
    darkUI = dark;
    const uint32_t line = dark ? 0x46515e : 0xd2dae3;
    const uint32_t surface = dark ? 0x292b2e : 0xffffff;
    auto paint = [&](const char *id, ui_property property, uint32_t rgb) {
        ui_binding_value color{};
        color.kind = UI_VALUE_COLOR;
        color.integer = 0xff000000u | rgb;
        node(id).setPropertyValue(property, color);
    };
    for (auto id : {"navCard", "navTools", "headerCard", "top", "detail", "options", "form", "statusCard",
                    "projectCard", "modalCard"})
    {
        paint(id, UI_PROPERTY_BACKGROUND, surface);
        paint(id, UI_PROPERTY_BORDER_BRUSH, dark ? 0x3d4146 : 0xdfe3e8);
    }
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
    for (auto id : {"cpuCard", "memCard", "netCard", "diskCard", "pidCard"})
    {
        paint(id, UI_PROPERTY_BACKGROUND, dark ? 0x21252b : 0xf7f9fc);
        paint(id, UI_PROPERTY_BORDER_BRUSH, dark ? 0x41464d : 0xdfe6ef);
    }
    for (auto id : {"cpuPeak", "memUsage", "netLabel", "diskLabel", "pidLabel", "statsHint"})
        paint(id, UI_PROPERTY_FOREGROUND, dark ? 0xb5c5d9 : 0x50647a);
    paint("cpuValue", UI_PROPERTY_FOREGROUND, dark ? 0x79c1ff : 0x0d60b3);
    paint("memValue", UI_PROPERTY_FOREGROUND, dark ? 0x51d9c3 : 0x00786b);
    for (auto id : {"mainFrame", "fileFrame", "projectFrame"})
        paint(id, UI_PROPERTY_BORDER_BRUSH, dark ? 0x41464d : 0xe4e8ed);
    paint("projectInfoBox", UI_PROPERTY_BACKGROUND, dark ? 0x1e2024 : 0xf3f6fa);
    paint("projectInfoBox", UI_PROPERTY_BORDER_BRUSH, line);
    paint("logPanel", UI_PROPERTY_BACKGROUND, dark ? 0x1e2024 : 0xf3f6fa);
    paint("logPanel", UI_PROPERTY_BORDER_BRUSH, line);
    const uint32_t resultSurface = dark ? 0x1e2024 : 0xf3f6fa;
    paint("transfers", UI_PROPERTY_BACKGROUND, resultSurface);
    paint("transfers", UI_PROPERTY_BORDER_BRUSH, line);
    for (auto id : resultIds)
    {
        auto result = node(id).nativeHandle();
        std::string_view name(id);
        uint32_t fill = name == "output" || name == "preview" || name == "cmd" ? surface : resultSurface;
        ui_node_set_theme_color(result, UI_THEME_CONTROL, fill);
        ui_node_set_theme_color(result, UI_THEME_DIVIDER, fill);
    }
    paint("licensePanel", UI_PROPERTY_BACKGROUND, dark ? 0x1e2024 : 0xf3f6fa);
    paint("licensePanel", UI_PROPERTY_BORDER_BRUSH, line);
    const uint32_t heading = dark ? 0x353b43 : 0xedf2f8;
    for (auto id : {"mainHead", "fileHead", "projectHead"})
        paint(id, UI_PROPERTY_BACKGROUND, heading);
    for (auto id : {"mainRule", "fileRule", "projectRule"})
        paint(id, UI_PROPERTY_BACKGROUND, dark ? 0x586779 : 0xc3cfdd);
    for (auto id : {"main", "fileGrid", "projectGrid"})
        sunfleck::detail::check(ui_node_set_theme_color(node(id).nativeHandle(), UI_THEME_CONTROL, heading));
    paint("grip", UI_PROPERTY_BACKGROUND, dark ? 0x738295 : 0xaebaca);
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
// DataGrid owns the virtualized cells. Reuse a small pool of non-interactive
// borders in the clipped overlay and follow the arranged rows in logical units.
static void selectionBar(App &app, sunfleck::Node canvas, uint32_t index, ui_point row, bool dark)
{
    constexpr double halfWidth = 2;
    bool create = index == canvas.childCount(UI_VISUAL_TREE);
    auto bar = create ? app.createNode(UI_BORDER) : canvas.child(UI_VISUAL_TREE, index);
    if (create)
    {
        bar.setWidth(2 * halfWidth);
        bar.setHeight(18);
        ui_binding_value radius{};
        const double corners[]{halfWidth, halfWidth, halfWidth, halfWidth};
        radius.kind = UI_VALUE_CORNER_RADIUS;
        radius.geometry = corners;
        bar.setPropertyValue(UI_PROPERTY_CORNER_RADIUS, radius);
        canvas.append(bar);
    }
    bar.setCanvasPosition(row.x - halfWidth, row.y + 5);
    ui_binding_value fill{};
    fill.kind = UI_VALUE_COLOR;
    fill.integer = dark ? 0xff90caffu : 0xff0f60aau;
    if (bar.propertyValue(UI_PROPERTY_BACKGROUND).integer != fill.integer)
        bar.setPropertyValue(UI_PROPERTY_BACKGROUND, fill);
}

static uint32_t rowFill(bool dark)
{
    return dark ? 0x2d2d2d : 0xf7f9fb;
}

// A separate glyph column keeps display decoration outside names and sort keys.
void Desktop::decorateRows()
{
    if ((kind >= 4 && kind != 6) || !form.empty())
        return;
    for (bool file : {false, true})
    {
        if ((file && tab != "files") || (!file && maximized))
            continue;
        auto grid = node(kind == 6 ? "projectGrid" : file ? "fileGrid" : "main");
        auto canvas = node(kind == 6 ? "projectGridBars" : file ? "fileGridBars" : "mainBars");
        const auto &table = kind == 6 ? projectTable : file ? files : list;
        uint32_t bars = 0;
        for (uint32_t index = 0; index < grid.childCount(UI_VISUAL_TREE); index++)
        {
            auto item = grid.child(UI_VISUAL_TREE, index);
            const auto key = item.text();
            const bool selected = table.picked.contains(key);
            const bool hover = hoverRow && item.debugId() == hoverRow;
            auto background = selected ? (darkUI ? 0x274969 : 0xcde6ff) : rowFill(darkUI);
            if (hover)
                background = selected ? (darkUI ? 0x315d82 : 0xb8dbff) : (darkUI ? 0x374656 : 0xe1effe);
            if (kind == 6)
            {
                auto projectRow = std::ranges::find(table.rows, key, &Row::key);
                if (projectRow != table.rows.end() && projectRow->raw.contains("profileDisabled") &&
                    projectRow->raw["profileDisabled"] == true)
                    background = darkUI ? (hover ? 0x513d23 : 0x44351f) : (hover ? 0xffe4ae : 0xffefce);
            }
            ui_node_set_theme_color(item.nativeHandle(), UI_THEME_SELECTED, background);
            ui_node_set_theme_color(item.nativeHandle(), UI_THEME_CONTROL, background);
            if (selected)
                selectionBar(app, canvas, bars++, canvas.fromWindow(item.toWindow({})), darkUI);
            if (!file || !item.childCount(UI_VISUAL_TREE))
                continue;
            auto cells = item.child(UI_VISUAL_TREE, 0);
            for (uint32_t j = 0; j < std::min(2u, cells.childCount(UI_VISUAL_TREE)); ++j)
            {
                auto cell = cells.child(UI_VISUAL_TREE, j);
                auto symbol = cell.text();
                if (symbol != "\ue8b7" && symbol != "\ue8a5" && symbol != "\ue71b" && symbol != "\ue9ce")
                    continue;
                ui_binding_value value{};
                value.kind = UI_VALUE_COLOR;
                value.integer = 0xff000000u | (symbol == "\ue8b7" ? (darkUI ? 0xffce68 : 0xb76c00)
                                                                  : (darkUI ? 0x91caff : 0x196baf));
                if (cell.propertyValue(UI_PROPERTY_FOREGROUND).integer == value.integer)
                    continue;
                cell.setPropertyValue(UI_PROPERTY_FOREGROUND, value);
                value.kind = UI_VALUE_STRING;
                value.string = "Segoe Fluent Icons";
                cell.setPropertyValue(UI_PROPERTY_FONT_FAMILY, value);
                value.kind = UI_VALUE_DOUBLE;
                value.number = 17;
                cell.setPropertyValue(UI_PROPERTY_FONT_SIZE, value);
            }
        }
        for (; bars < canvas.childCount(UI_VISUAL_TREE); ++bars)
            canvas.child(UI_VISUAL_TREE, bars).setCanvasPosition(0, -32);
    }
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
    // DataGrid realizes and paints new items inside poll(), before decorateRows can reach them.
    // Give both native states the same initial fill. Keep Fluent 2 colors on the static controls.
    sunfleck::loadTheme(
        app,
        std::format(
            "<Theme Base='Fluent2' Compact='true' Dark='{0}'><Resource Key='window_padding' Value='0'/>"
            "<Resource Key='control' Value='#{1:06x}'/><Resource Key='selected' Value='#{1:06x}'/></Theme>",
            dark, rowFill(dark)));
    auto restoreControls = [&](auto &self, sunfleck::Node control) -> void {
        auto handle = control.nativeHandle();
        uint64_t identity = 0;
        if (ui_node_get_item_identity(handle, &identity) == UI_OK && identity)
            return;
        ui_node_set_theme_color(handle, UI_THEME_CONTROL, dark ? 0x303030 : 0xf5f5f5);
        ui_node_set_theme_color(handle, UI_THEME_SELECTED, dark ? 0x294762 : 0xcde5fb);
        for (uint32_t i = 0; i < control.childCount(UI_VISUAL_TREE); ++i)
            self(self, control.child(UI_VISUAL_TREE, i));
    };
    restoreControls(restoreControls, app.fleckRoot());
    appearance(dark);
    view.stopCaption.set(iconCaption(t("stop")));
    view.restartCaption.set(iconCaption(t("restart")));
    view.terminalCaption.set(iconCaption(t("terminal")));
    view.tagCaption.set(iconCaption(t("tag")));
    view.inspectCaption.set(iconCaption(t("inspect")));
    view.killCaption.set(iconCaption(t("kill")));
    view.removeCaption.set(iconCaption(t("remove")));
    view.pruneCaption.set(t("prune"));
    view.okCaption.set(t("ok"));
    view.createCaption.set(t("create"));
    view.uploadCaption.set(iconCaption(t("upload")));
    view.uploadDirCaption.set(iconCaption(t("uploadDir")));
    view.downloadCaption.set(iconCaption(t("download")));
    view.cancelCaption.set(iconCaption(t("cancel")));
    view.retryCaption.set(t("retry"));
    view.cancelAllCaption.set(t("cancelAll"));
    view.openDirCaption.set(t("openDir"));
    view.clearTransfersCaption.set(t("clearTransfers"));
    view.closeTransfersCaption.set(t("closeTransfers"));
    view.jobsCaption.set(iconCaption(t("jobs")));
    view.openCaption.set(iconCaption(t("open")));
    view.copyCaption.set(t("copy"));
    view.saveCaption.set(t("save"));
    view.goCaption.set(t("go"));
    view.themeLabel.set(t("theme"));
    view.languageLabel.set(t("language"));
    view.autoLabel.set(t("auto"));
    view.intervalLabel.set(t("interval"));
    view.licensesCaption.set(t("licenses"));
    view.searchLabel.set(t("search"));
    view.logSearchLabel.set(t("search"));
    view.logClearCaption.set(t("logClear"));
    view.logErrorsCaption.set(t("logErrors"));
    view.followAppCaption.set(t("autoScroll"));
    view.followContainerCaption.set(t("autoScroll"));
    view.followProjectCaption.set(t("autoScroll"));
    node("followApp").setValue(followApp);
    node("followContainer").setValue(followContainer);
    node("followProject").setValue(followProject);
    view.applicationLogHint.set(t("logHint"));
    view.netLabel.set(t("netLabel"));
    view.diskLabel.set(t("diskLabel"));
    view.pidLabel.set(t("pidLabel"));
    view.memLabel.set(t("memory"));
    view.copyStatsCaption.set(t("copy"));
    view.copyPreviewCaption.set(t("copy"));
    view.rawCaption.set(iconCaption(t("inspect")));
    view.dismissCaption.set(t("cancel"));
    view.refreshCaption.set(iconCaption(t("refresh")));
    view.languageCaption.set(zh ? "简体中文" : "English");
    view.themeCaption.set(t(modes.at(theme)));
    view.refreshInterval.set(std::to_string(config.value("interval", 5)));
    view.autoCaption.set(config.value("auto", true) ? "✓  " + t("auto") : "○  " + t("auto"));
    view.hint.set(t("note") + "     8080:80/tcp ; 9000:90    ·    KEY=VALUE    ·    data:/data");
    columns();
    layout();
    display();
    fileRows();
    if (kind == 6)
        projectRows();
    if (tab == "stats")
        renderStats();
}
void Desktop::columns()
{
    Args titles = {t("projectName"), t("status"), t("services"), t("projectImage")};
    ui_data_grid_column projectColumns[] = {{"mark", "", 18, 0},
                                            {"c0", titles[0].c_str(), 215, 0},
                                            {"c1", titles[1].c_str(), 145, 0},
                                            {"c2", titles[2].c_str(), 120, 0},
                                            {"c3", titles[3].c_str(), 490, 0}};
    node("projectGrid").setGridColumns(projectColumns, 5);
    const Args definitions[] = {{"name", "image", "status", "CPU", "memory", "portsLabel", "created", "ID"},
                                {"repo", "tag", "ID", "size", "containers", "created"},
                                {"name", "driver", "scope", "mount", "used"},
                                {"name", "driver", "scope", "ID", "IPv4", "IPv6", "created"},
                                {"name", "type", "size", "mode", "modified", "target"}};
    const std::vector<int> widths[] = {{144, 128, 192, 64, 86, 220, 165, 108},
                                       {250, 130, 150, 110, 110, 220},
                                       {180, 130, 120, 300, 220},
                                       {190, 120, 105, 150, 80, 80, 230},
                                       {230, 104, 100, 134, 168, 200}};
    for (int page : {kind, 4})
    {
        if (page > 4)
            continue;
        Args labels, paths;
        std::vector<ui_data_grid_column> columns;
        int i = 0;
        for (auto key : definitions[page])
        {
            labels.push_back(t(key));
            paths.push_back("c" + std::to_string(i++));
        }
        columns.push_back({"mark", "", 18, 0});
        if (page == 4)
            columns.push_back({"symbol", "", 26, 0});
        for (int j = 0; j < i; j++)
            columns.push_back({paths[j].c_str(), labels[j].c_str(),
                               config.value("width" + std::to_string(page) + "_" + std::to_string(j),
                                            widths[page][j] * 1.0),
                               0});
        if (page == 0)
        {
            portColumnWidth = desiredPortWidth();
            columns[6].width = portColumnWidth;
        }
        node(page == 4 ? "fileGrid" : "main").setGridColumns(columns.data(), (uint32_t)columns.size());
        int sort = config.value("sort" + std::to_string(page), -1);
        if (page != 0 && sort >= 0 && sort < i)
            node(page == 4 ? "fileGrid" : "main")
                .sortColumn(sort + (page == 4 ? 2 : 1), config.value("desc" + std::to_string(page), false));
    }
}
double Desktop::desiredPortWidth() const
{
    constexpr double minimum = 220;
    double remaining = clientWidth - (config.value("collapsed", false) ? 66 : 176) - 114;
    const int otherWidths[] = {144, 128, 192, 64, 86, 0, 165, 108};
    for (int i : {0, 1, 2, 3, 4, 6, 7})
        remaining -= config.value("width0_" + std::to_string(i), double(otherWidths[i]));
    // Allow horizontal scrolling when a row publishes more ports than fit in the viewport.
    double content = minimum;
    for (const auto &row : cache[0])
        if (row.cells.size() > 5)
            content = std::max(content, 16. + row.cells[5].size() * 8.);
    double preferred = config.value("width0_5", remaining);
    return std::clamp(preferred, std::min(4096., content), 4096.);
}
void Desktop::updatePortWidth()
{
    if (kind != 0)
        return;
    double width = desiredPortWidth();
    if (width != portColumnWidth)
    {
        sunfleck::detail::check(ui_data_grid_set_column_width(node("main").nativeHandle(), 6, width));
        portColumnWidth = width;
    }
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
         file = tab == "files", has = list.current() != nullptr;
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
    view.collapseCaption.set(iconCaption(compactNav ? "" : "  WSLC Desktop"));
    view.containersCaption.set(iconCaption(compactNav ? "" : "  " + t("containers")));
    view.imagesCaption.set(iconCaption(compactNav ? "" : "  " + t("images")));
    view.volumesCaption.set(iconCaption(compactNav ? "" : "  " + t("volumes")));
    view.networksCaption.set(iconCaption(compactNav ? "" : "  " + t("networks")));
    view.appLogsCaption.set(iconCaption(compactNav ? "" : "  " + t("appLogs")));
    view.settingsCaption.set(iconCaption(compactNav ? "" : "  " + t("settings")));
    view.projectsCaption.set(iconCaption(compactNav ? "" : "  " + t("projects")));
    view.windowTitle.set(t(normal ? pages[kind] : form) + (showDetails && has ? "   /   " + list.current()->name : ""));
    view.resourceWorkspaceVisibility.set(normal && kind < 4);
    view.preferencesPageVisibility.set(normal && (kind == 4 || kind == 5));
    view.projectsPageVisibility.set(normal && kind == 6);
    view.projectSearchBoxVisibility.set(normal && kind == 6);
    view.projectSearchLabel.set(t("search"));
    view.preferencesVisibility.set(kind == 5);
    view.runtimeLogViewVisibility.set(kind == 4);
    view.licensesVisibility.set(kind == 5 && licensesOpen);
    node("licenses").setValue(licensesOpen);
    view.licenseChevron.set(licensesOpen ? "\ue70e" : "\ue70d");
    view.actionFormVisibility.set(!normal);
    view.primaryActionVisibility.set(normal && kind != 5);
    view.primaryCaption.set(iconCaption(kind == 4 ? t("copy") : t(kind == 0 ? "run" : kind == 1 ? "pull" : "create")));
    view.primaryGlyph.set(kind == 4 ? "\ue8c8" : kind == 1 ? "\ue896" : "\ue710");
    view.maxGlyph.set(maximized ? "\ue73f" : "\ue740");
    view.refreshActionVisibility.set(normal && kind != 5);
    view.refreshCaption.set(iconCaption(t("refresh")));
    enable("primary", !actions || kind == 4);
    if (kind == 6)
        projectLayout();
    view.cancelOperationVisibility.set(actions);
    view.abortCaption.set(t("cancel"));
    view.startActionVisibility.set(kind < 2);
    view.containerActionsVisibility.set(kind == 0);
    for (auto id : {"start", "stop", "restart", "kill", "terminal"})
    {
        enable(id,
               has && !actions &&
                   (kind == 1 || (S(id) == "start" ? !list.current()->running : list.current()->running) ||
                    list.picked.size() > 1));
    }
    view.startCaption.set(iconCaption(t(kind == 1 ? "run" : "start")));
    view.tagActionVisibility.set(kind == 1);
    enable("tag", has);
    enable("remove", has && !actions);
    enable("inspect", has);
    view.showAllActionVisibility.set(kind == 0);
    view.pruneActionVisibility.set(kind < 2);
    view.allCaption.set((config.value("all", true) ? "✓  " : "○  ") + t("all"));
    view.resourceDetailsVisibility.set(showDetails);
    view.resourceListVisibility.set(!maximized);
    view.detailsSplitterVisibility.set(showDetails && !maximized);
    if (dragging && (!normal || !showDetails || maximized))
        endResize();
    arrangeWorkspace();
    view.containerDetailTabsVisibility.set(kind == 0);
    for (auto id : {"overview", "logs", "files", "stats", "raw"})
    {
        node(id).setValue(tab == id);
    }
    view.overviewCaption.set(iconCaption("  " + t("overview")));
    view.logsCaption.set(iconCaption("  " + t("logs")));
    view.filesCaption.set(iconCaption("  " + t("files")));
    view.statsCaption.set(iconCaption("  " + t("stats")));
    view.rawCaption.set(iconCaption("  " + t("inspect")));
    view.detailViewerVisibility.set(!file && tab != "stats");
    view.statsPanelVisibility.set(tab == "stats");
    view.fileBrowserVisibility.set(file);
    view.pauseLogsVisibility.set(tab == "logs");
    view.followContainerVisibility.set(tab == "logs");
    view.timestampsVisibility.set(tab == "logs");
    view.pauseCaption.set(t(logging ? "pause" : "resume"));
    view.timestampsCaption.set((timeLog ? "✓ " : "") + t("timestamps"));
    view.transferListVisibility.set(panel);
    view.filePreviewVisibility.set(previewOpen);
    node("fileBody")
        .setGridTracks(
            {{UI_GRID_STAR, 1}},
            {{UI_GRID_STAR, 1}, {UI_GRID_PIXELS, previewOpen ? config.value("previewWidth", 360.) : 0.}});
    view.hiddenCaption.set(iconCaption(t("hidden")));
    node("hidden").setValue(config.value("hidden", true));
    node("jobs").setValue(panel);
    enable("back", !back.empty());
    enable("forward", !forward.empty());
    enable("up", folder.path != "/" && !folder.path.empty());
    for (auto id : {"upload", "uploadDir"})
        enable(id, !reading && !folder.snapshot && !folder.id.empty());
    enable("download", !reading && !files.picked.empty());
    enable("open", !reading && !files.picked.empty());
    view.resourceCountText.set((list.rows.empty() ? t("empty") : std::to_string(resourceCount) + " " + t("items")) +
                      "     ·     " + t("selected") + " " + std::to_string(list.picked.size()));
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
    auto old = list.current();
    S previous = list.focus;
    bool running = old && old->running;
    for (auto r : cache[kind])
    {
        if (kind == 0 && !r.running && !config.value("all", true))
            continue;
        if (!contains(r.name + " " + r.key + " " + field(r.raw, "Image") + " " +
                          compose::label(r, compose::projectKey),
                      view.resourceSearch.get()))
            continue;
        if (!kind && r.running && stats.contains(r.key))
        {
            auto &j = stats[r.key];
            r.cells[3] = field(j, "CPUPerc");
            r.cells[4] = field(j, "MemUsage");
        }
        rows.push_back(std::move(r));
    }
    resourceCount = rows.size();
    if (kind == 0)
    {
        // Keep headers adjacent to their services when sorting.
        auto column = config.value("sort0", -1);
        bool descending = config.value("desc0", false);
        if (column >= 0 && column < 8)
            std::stable_sort(rows.begin(), rows.end(), [&](auto &a, auto &b) {
                return descending ? a.cells[column] > b.cells[column] : a.cells[column] < b.cells[column];
            });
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
            bool closed = foldedContainers.contains(name) && view.resourceSearch.get().empty();
            S count = std::to_string(std::ranges::count_if(children, [](auto &c) { return c.running; })) +
                      " / " + std::to_string(children.size());
            rows.push_back({"group:" + name,
                            "",
                            name,
                            {(closed ? "▸  " : "▾  ") + name, "Compose", count, "", "", "", "", ""}});
            if (!closed)
                for (auto &r : children)
                {
                    r.cells[0] = "    " + r.name;
                    rows.push_back(std::move(r));
                }
        }
        for (auto &r : standalone)
            rows.push_back(std::move(r));
    }
    list.update(std::move(rows));
    updatePortWidth();
    auto current = list.current();
    if (!current && !tab.empty())
        detail("");
    else if (current && (previous != list.focus || current->running != running) && !tab.empty())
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
Args Desktop::inputs()
{
    Args v;
    for (int i = 0; i < 10; i++)
        v.push_back(trim(view.formInputs[i]->get()));
    v.push_back(removeAfter ? "1" : "0");
    return v;
}
void Desktop::enterForm(S name)
{
    form = name;
    removeAfter = false;
    bool run = name == "run";
    auto row = list.current();
    Args labels = {"image", "name",    "command", "publish", "env",
                   "vol",   "network", "workdir", "user",    "policy"};
    if (!run)
        labels[0] = name == "tag" ? "target" : name == "pull" ? "image" : "name";
    for (int i = 0; i < 10; i++)
    {
        view.formLabels[i]->set(t(labels[i]));
        view.formInputs[i]->set(run && !i && kind == 1 && row ? row->target : "");
    }
    view.runFieldsVisibility.set(run);
    view.rmCaption.set("○  " + t("rm"));
    view.okCaption.set(t(name));
    view.commandPreview.set("");
    layout();
}
void Desktop::select(bool file, S key, bool ctrl, bool twice, bool menu)
{
    if (!file && kind == 0 && key.starts_with("group:"))
    {
        if (view.resourceSearch.get().empty() && !foldedContainers.erase(key.substr(6)))
            foldedContainers.insert(key.substr(6));
        display();
        return;
    }
    Table &table = file ? files : list;
    if (!menu || !table.picked.contains(key))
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
        view.fileInfo.set(t("selected") + " " + std::to_string(table.picked.size()) + "   ·   " + row->key);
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
        list.update({});
        kind = int(it - pages.begin());
        licensesOpen = false;
        view.resourceSearch.set("");
        columns();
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
        updatePortWidth();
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
        if (!licensesOpen && view.licenseSummary.get().empty())
        {
            view.licenseSummary.set(S(embeddedText(L"THIRD_PARTY")));
            view.sunfleckLicense.set(S(embeddedText(L"SUNFLECK_MIT")));
            view.jsonLicense.set(S(embeddedText(L"JSON_MIT")));
            view.yamlLicense.set(S(embeddedText(L"YAML_MIT")));
            view.archiveLicense.set(S(embeddedText(L"ARCHIVE_COPY")));
            view.zlibLicense.set(S(embeddedText(L"ZLIB_COPY")));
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
            config["interval"] = std::clamp(std::stoi(view.refreshInterval.get()), 2, 300);
        translate();
        save();
        notice(t("completed"));
        return;
    }
    auto row = list.current();
    if (id == "primary")
    {
        if (kind == 4)
        {
            clipboard(hwnd, view.applicationLogText.get());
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
        view.formInputs[4]->set("");
        view.formInputs[2]->set("");
        form.clear();
        layout();
        return;
    }
    if (id == "rm")
    {
        removeAfter = !removeAfter;
        view.rmCaption.set((removeAfter ? "✓  " : "○  ") + t("rm"));
        return;
    }
    if (id == "ok" || id == "create")
    {
        if (actions)
            return;
        auto v = inputs();
        if (v[0].empty() || v[0].front() == '-')
            throw std::runtime_error("@invalid");
        Args a;
        int dest = kind;
        if (form == "run")
        {
            a = runArgs(v, id == "create");
            dest = 0;
        }
        else if (form == "tag")
        {
            if (!row)
                throw std::runtime_error("@select");
            a = {"image", "tag", row->target, v[0]};
        }
        else
            a = {resources[kind], form, v[0]};
        form.clear();
        view.formInputs[4]->set("");
        view.formInputs[2]->set("");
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
        clipboard(hwnd, view.detailText.get());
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
        for (auto &r : list.rows)
            if (!r.target.empty() && list.picked.contains(r.key))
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
        navigate(view.filePath.get());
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
        clipboard(hwnd, view.filePreviewText.get());
    if (id == "copyName" || id == "copyPath")
    {
        S value;
        for (auto &f : files.rows)
            if (files.picked.contains(f.key))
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
