#include <ole2.h>
#include "App/Resources.h"
#include "../../resources/Icon.h"
#include "ViewModels/Desktop.h"
#include <commctrl.h>
#include <windowsx.h>
#include <sunfleck/fleck_page.hpp>

std::unique_ptr<sunfleck::FleckPage<Desktop>> loadDesktopView(App &app, Desktop &model);
// DataGrid does not expose a selection model. Resolve realized item labels, not positions:
// sorting, virtualization and scrolling can all change the index of a visible item.
bool Desktop::click(int x, int y, bool menu)
{
    if (modal() || (kind >= 4 && kind != 6) || !form.empty())
        return false;
    // A debug snapshot includes every model, binding and component property.
    // Reject ordinary buttons/inputs using arranged anchors before building that expensive table snapshot.
    auto withinTable = [&](const char *grid, const char *footer) {
        const auto top = node(grid).toWindow({});
        const auto bottom = node(footer).toWindow({});
        const auto scale = pixelScale();
        return x >= top.x * scale && y >= top.y * scale && y < bottom.y * scale;
    };
    const bool tableHit = kind == 6 ? withinTable("projectGrid", "profileLabel")
        : ((!maximized && withinTable("main", "count")) ||
           (tab == "files" && withinTable("fileGrid", "fileInfo")));
    if (!tableHit)
    {
        return false;
    }
    auto data = Json::parse(app.debugSnapshot(), [](int depth, Json::parse_event_t event, Json &v) {
        if (event != Json::parse_event_t::key)
            return true;
        if (depth == 1)
            return v == "nodes";
        if (depth == 3)
            return v == "type" || v == "id" || v == "parent" || v == "text" || v == "fleckId" ||
                   v == "bounds" || v == "bindings";
        return true;
    });
    auto hit = [&](const Json &j) {
        auto b = j.at("bounds").get<std::array<int, 4>>();
        return x >= b[0] && y >= b[1] && x < b[2] && y < b[3];
    };
    for (auto &grid : data.at("nodes"))
    {
        if (grid["type"] != "DataGrid" || !hit(grid))
            continue;
        if (kind == 6)
        {
            if (grid["fleckId"] != "projectGrid")
                continue;
            double scale = hwnd ? GetDpiForWindow(hwnd) / 96. : 1.;
            if (y < grid["bounds"][1].get<int>() + 28 * scale)
                return true;
            for (auto &item : data["nodes"])
                if (item["type"] == "ListItem" && item["parent"] == grid["id"] && hit(item))
                {
                    S key = item["text"];
                    post([this, key] {
                        if (!modal() && kind == 6)
                            projectSelect(key);
                    });
                    return true;
                }
            return false;
        }
        if (grid["fleckId"] == "projectGrid")
            continue;
        bool file = grid["fleckId"] == "fileGrid";
        if ((file && tab != "files") || (!file && maximized))
            continue;
        // Track column actions by binding path, including horizontally scrolled cells.
        if (!menu)
        {
            S first, visual;
            for (auto &n : data["nodes"])
                if (n["type"] == "ListItem" && n["parent"] == grid["id"])
                {
                    first = n["id"];
                    break;
                }
            if (!first.empty())
            {
                for (auto &n : data["nodes"])
                    if (n["type"] == "Grid" && n["parent"] == first)
                    {
                        visual = n["id"];
                        break;
                    }
                auto top = grid["bounds"][1].get<int>();
                double scale = hwnd ? GetDpiForWindow(hwnd) / 96. : 1.;
                if (!visual.empty() && y < top + 28 * scale)
                {
                    for (auto &n : data["nodes"])
                        if (n["parent"] == visual && n["type"] == "TextBlock")
                        {
                            auto cells = n["bounds"].get<std::array<int, 4>>();
                            auto path = field(n["bindings"][0], "path");
                            if (!path.starts_with("c"))
                                continue;
                            int index = std::stoi(path.substr(1));
                            S page = std::to_string(file ? 4 : kind);
                            if (abs(cells[2] - x) <= 4 * scale)
                            {
                                resizing = "width" + page + "_" + std::to_string(index);
                                widthStart = (cells[2] - cells[0]) / scale;
                                resizeX = x;
                                return false;
                            }
                            if (x >= cells[0] && x < cells[2])
                            {
                                bool desc = config.value("sort" + page, -1) == index &&
                                            !config.value("desc" + page, false);
                                config["sort" + page] = index;
                                config["desc" + page] = desc;
                                if (!file && kind == 0)
                                {
                                    display();
                                    return true;
                                }
                                node(file ? "fileGrid" : "main").sortColumn(index + (file ? 2 : 1), desc);
                                return true;
                            }
                        }
                }
            }
        }
        for (auto &item : data["nodes"])
        {
            if (item["type"] != "ListItem" || item["parent"] != grid["id"] || !hit(item))
                continue;
            S key = item["text"];
            static S previous;
            static ULONGLONG at = 0;
            auto now = GetTickCount64();
            bool twice = key == previous && now - at < GetDoubleClickTime() && !menu;
            previous = key;
            at = twice ? 0 : now;
            bool ctrl = GetKeyState(VK_CONTROL) < 0;
            post([this, file, key, ctrl, twice, menu] {
                if (modal())
                    return;
                auto &table = file ? files : list;
                if (std::ranges::any_of(table.rows, [&](auto &r) { return r.key == key; }))
                    select(file, key, ctrl, twice, menu);
            });
            return true;
        }
    }
    return false;
}
// The SDK reports arranged bounds in client pixels. Cache the entire gap, not just the grip.
bool Desktop::onSplitter(POINT pt)
{
    if (modal() || kind >= 4 || !form.empty() || tab.empty() || maximized)
        return false;
    const auto top = node("splitter").toWindow({});
    const auto bottom = node("detail").toWindow({});
    const auto scale = pixelScale();
    const int inset = MulDiv(int(std::round((bottom.y - top.y) * scale)), 3, 8);
    if (pt.x < top.x * scale || pt.y < top.y * scale - inset || pt.y >= bottom.y * scale + inset)
    {
        return false;
    }
    if (!splitterBounds)
    {
        auto tree = Json::parse(app.debugSnapshot());
        for (const auto &n : tree.at("nodes"))
            if (n["fleckId"] == "splitter")
            {
                auto b = n.at("bounds").get<std::array<int, 4>>();
                if (b[3] > b[1])
                {
                    // Extend the 8 DIP gap into the card padding to keep a 14 DIP drag target.
                    const int inset = MulDiv(b[3] - b[1], 3, 8);
                    splitterBounds = RECT{b[0], b[1] - inset, b[2], b[3] + inset};
                }
                break;
            }
    }
    return splitterBounds && PtInRect(&*splitterBounds, pt);
}

void Desktop::resizeDetail(int y)
{
    if (!dragging)
        return;
    const auto &drag = *dragging;
    int next = boundedHeight(drag.startHeight + MulDiv(drag.startY - y, 96, drag.dpi));
    if (next != detailHeight)
    {
        detailHeight = next;
        arrangeWorkspace();
    }
}

void Desktop::endResize()
{
    dragging.reset();
    if (hwnd && GetCapture() == hwnd)
        ReleaseCapture();
}

// The SDK owns the window class. Keep our two window icons alive until replaced or exit.
static void setWindowIcons(HWND window, UINT dpi)
{
    using Icon = std::unique_ptr<std::remove_pointer_t<HICON>, decltype(&DestroyIcon)>;
    static Icon smallIcon(nullptr, DestroyIcon), largeIcon(nullptr, DestroyIcon);
    auto load = [&](Icon &icon, WPARAM kind, int metric) {
        int size = GetSystemMetricsForDpi(metric, dpi);
        auto handle = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_WSLC_DESKTOP),
                                                   IMAGE_ICON, size, size, 0));
        if (handle)
        {
            SendMessageW(window, WM_SETICON, kind, reinterpret_cast<LPARAM>(handle));
            icon.reset(handle);
        }
    };
    load(smallIcon, ICON_SMALL, SM_CXSMICON);
    load(largeIcon, ICON_BIG, SM_CXICON);
}

static LRESULT CALLBACK windowProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ctx)
{
    auto &vm = *reinterpret_cast<Desktop *>(ctx);
    try
    {
        // TextArea handles Ctrl+C and Ctrl+A itself. Keep output fields read-only on Windows.
        if (((msg == WM_CHAR && wp != 1 && wp != 3) || (msg == WM_KEYDOWN && wp == VK_DELETE) ||
             msg == WM_CUT || msg == WM_PASTE || msg == WM_CLEAR || msg == WM_UNDO || msg == WM_IME_CHAR ||
             msg == WM_IME_COMPOSITION || msg == WM_IME_STARTCOMPOSITION) && vm.resultHasFocus())
            return 0;
        if (msg == WM_GETMINMAXINFO)
        {
            auto info = reinterpret_cast<MINMAXINFO *>(lp);
            auto dpi = GetDpiForWindow(window);
            info->ptMinTrackSize = {MulDiv(960, dpi, 96), MulDiv(640, dpi, 96)};
            return 0;
        }
        if (msg == WM_MOUSEMOVE || msg == WM_MOUSELEAVE || msg == WM_MOUSEWHEEL)
            vm.hoverRow = 0;
        if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT)
        {
            POINT pt{};
            if (vm.dragging || (GetCursorPos(&pt) && ScreenToClient(window, &pt) && vm.onSplitter(pt)))
            {
                SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
                return TRUE;
            }
        }
        if (msg == WM_SIZE || msg == WM_DPICHANGED)
            vm.splitterBounds.reset();
        if (msg == WM_DPICHANGED)
            setWindowIcons(window, LOWORD(wp));
        if (msg == WM_LBUTTONDOWN && vm.onSplitter({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}))
        {
            SetCapture(window);
            if (GetCapture() == window)
                vm.dragging = Desktop::DetailDrag{GET_Y_LPARAM(lp), vm.boundedHeight(vm.detailHeight),
                                                  GetDpiForWindow(window)};
            return 0;
        }
        if (vm.dragging)
        {
            if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONUP)
            {
                vm.resizeDetail(GET_Y_LPARAM(lp));
                if (msg == WM_LBUTTONUP)
                    vm.endResize();
                return 0;
            }
            if (msg == WM_KEYDOWN && wp == VK_ESCAPE)
            {
                vm.resizeDetail(vm.dragging->startY);
                vm.endResize();
                return 0;
            }
            if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE || msg == WM_DPICHANGED || msg == WM_CLOSE)
                vm.endResize();
        }
        if (msg == WM_SIZE && wp != SIZE_MINIMIZED)
        {
            auto dpi = GetDpiForWindow(window);
            int logicalWidth = MulDiv(LOWORD(lp), 96, dpi);
            int logicalHeight = MulDiv(HIWORD(lp), 96, dpi);
            vm.post([&vm, logicalWidth, logicalHeight] {
                vm.clientWidth = logicalWidth;
                vm.fitHeight(logicalHeight);
                vm.updatePortWidth();
            });
        }
        if (msg == WM_LBUTTONUP && !vm.resizing.empty())
        {
            const bool port = vm.resizing == "width0_5";
            vm.config[vm.resizing] = std::clamp(
                vm.widthStart + (GET_X_LPARAM(lp) - vm.resizeX) * 96. / GetDpiForWindow(window),
                port ? 220. : 32., port ? 4096. : 2048.);
            if (port)
            {
                vm.portColumnWidth = 0;
                vm.post([&vm] { vm.updatePortWidth(); });
            }
            vm.resizing.clear();
        }
        if (msg == WM_SETTINGCHANGE && vm.config.value("theme", 0) == 0)
            vm.post([&vm] { vm.translate(); });
        if (msg == WM_CLOSE)
            vm.save();
        if (msg == WM_KEYDOWN && wp == VK_F5)
        {
            vm.invoke(vm.tab == "files" ? "reload" : "refresh");
            return 0;
        }
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE)
        {
            if (vm.modal())
            {
                if (!(lp & (1LL << 30)))
                    vm.act_modalCancel();
                return 0;
            }
            vm.invoke(vm.form.empty() ? "close" : "dismiss");
            return 0;
        }
        if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_LBUTTONDBLCLK)
        {
            if (vm.click(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), msg == WM_RBUTTONDOWN))
                return 0;
        }
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(window, windowProc, id);
    }
    catch (std::exception &e)
    {
        vm.notice(e.what(), true);
    }
    return DefSubclassProc(window, msg, wp, lp);
}
static void dump(App &app, S name)
{
    uint32_t w = 0, h = 0;
    auto pixels = ui_app_pixels(app.nativeHandle(), &w, &h);
    if (!pixels)
        return;
    BITMAPFILEHEADER fh{0x4d42, (DWORD)(54 + w * h * 4), 0, 0, 54};
    BITMAPINFOHEADER ih{40, (LONG)w, -(LONG)h, 1, 32, BI_RGB};
    std::ofstream out(name + ".bmp", std::ios::binary);
    out.write((char *)&fh, 14);
    out.write((char *)&ih, 40);
    for (size_t i = 0; i < size_t(w) * h * 4; i += 4)
    {
        char p[] = {(char)pixels[i + 2], (char)pixels[i + 1], (char)pixels[i], (char)255};
        out.write(p, 4);
    }
}
static std::optional<RECT> startupBounds(const Json &config)
{
    auto it = config.find("rect");
    if (it == config.end() || !it->is_array() || it->size() != 4)
        return {};
    for (const auto &v : *it)
        if (!v.is_number_integer() || v < INT_MIN || v > INT_MAX)
            return {};
    auto r = it->get<std::array<LONG, 4>>();
    RECT rect{r[0], r[1], r[2], r[3]};
    const auto width = int64_t(rect.right) - rect.left;
    const auto height = int64_t(rect.bottom) - rect.top;
    if (width <= 0 || height <= 0 || width > INT_MAX || height > INT_MAX)
        return {};
    MONITORINFO info{sizeof(info)};
    auto monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONULL);
    if (!monitor || !GetMonitorInfoW(monitor, &info))
        return {};
    // GetWindowPlacement stores workspace coordinates. Creation uses screen coordinates.
    OffsetRect(&rect, info.rcWork.left - info.rcMonitor.left, info.rcWork.top - info.rcMonitor.top);
    return rect;
}

// Sunfleck creates and shows the HWND in one call. Supply the bounds during creation,
// only for the main window on this UI thread, before Windows chooses its initial DPI.
class InitialPlacement
{
    inline static thread_local const RECT *pending = nullptr;
    HHOOK hook = nullptr;

    static LRESULT CALLBACK create(int code, WPARAM wp, LPARAM lp)
    {
        if (code == HCBT_CREATEWND && pending)
        {
            auto *cs = reinterpret_cast<CBT_CREATEWNDW *>(lp)->lpcs;
            wchar_t cls[128]{};
            if (!cs->hwndParent && !(cs->style & WS_CHILD) &&
                GetClassNameW(reinterpret_cast<HWND>(wp), cls, 128) &&
                std::wstring_view(cls) == L"SunfleckPreview")
            {
                cs->x = pending->left;
                cs->y = pending->top;
                cs->cx = pending->right - pending->left;
                cs->cy = pending->bottom - pending->top;
                pending = nullptr;
            }
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }

  public:
    explicit InitialPlacement(const std::optional<RECT> &bounds)
    {
        if (bounds)
        {
            hook = SetWindowsHookExW(WH_CBT, create, nullptr, GetCurrentThreadId());
            if (hook)
                pending = &*bounds;
        }
    }
    ~InitialPlacement()
    {
        pending = nullptr;
        if (hook)
            UnhookWindowsHookEx(hook);
    }
};

static int run(bool test, bool capture, bool smoke, bool inputTest)
{
    App app(test ? UI_SOFTWARE : UI_AUTO, test);
    Desktop vm(app, test);
    auto page = loadDesktopView(app, vm);
    vm.init();
    const auto initial = startupBounds(vm.config);
    {
        InitialPlacement placement(initial);
        app.openWindow();
    }
    if (test)
    {
        auto resizeHost = [&](uint32_t width, uint32_t height, uint32_t dpi) {
            sunfleck::detail::check(ui_host_resize(app.nativeHandle(), width, height, dpi));
            vm.hostDpi = dpi;
        };
        if (startupBounds(Json{{"rect", {1, 2, 0, 0}}}) || startupBounds(Json{{"rect", {"bad", 2, 3, 4}}}) ||
            startupBounds(Json{{"rect", {1, 2}}}))
            return 29;
        auto paint = [&](S name) {
            for (int i = 0; i < 3; i++)
            {
                page->poll(0);
                vm.afterPoll();
                vm.decorateRows();
            }
            if (auto err = page->takeError())
                std::rethrow_exception(err);
            if (capture)
            {
                dump(app, name);
                std::ofstream(name + ".json") << app.debugSnapshot();
            }
        };
        auto editText = [&](const char *id, std::string_view text) {
            if (ui_host_focus(app.nativeHandle(), 1) != UI_OK)
                return false;
            vm.node(id).focus();
            ui_host_text_state editor{sizeof(editor), 1};
            const auto size = static_cast<uint32_t>(text.size());
            return ui_host_text_read(app.nativeHandle(), &editor) == UI_OK && editor.active &&
                   ui_host_text_update(app.nativeHandle(), editor.session, editor.revision, text.data(), size, size,
                                       size, 0) == UI_OK;
        };
        vm.cache[0] = parseRows(
            0,
            R"({"ID":"a123456789000","Names":"web","Image":"nginx:alpine","State":"running","Status":"Up 5 minutes","Ports":"127.0.0.1:8080->80/tcp"}
{"ID":"b123456789000","Names":"redis","Image":"redis:7","State":"exited","Status":"Exited 0"})");
        vm.display();
        // The engine version is populated asynchronously after the first frame.
        page->poll(0);
        vm.afterPoll();
        vm.post([&] { vm.view.engineVersion.set("wslc 3.0.5.0"); });
        paint("home");
        // Exercise SDK hit testing and generated commands before direct model actions can hide input regressions.
        auto pointerClick = [&](const char *id) {
            const auto point = vm.node(id).toWindow({18, 18});
            // Desktop's native window subclass runs this before the SDK sees the pointer.
            if (vm.click(int(point.x), int(point.y), false))
            {
                throw std::runtime_error("Desktop intercepted a command button");
            }
            for (auto event : {UI_POINTER_DOWN, UI_POINTER_UP})
            {
                sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), event, int(point.x), int(point.y)));
            }
            page->poll(0);
            vm.afterPoll();
            if (auto err = page->takeError())
            {
                std::rethrow_exception(err);
            }
        };
        if (vm.node("promptView").propertyValue(UI_PROPERTY_VISIBILITY).integer != UI_COLLAPSED)
        {
            return 91;
        }
        pointerClick("images");
        if (vm.kind != 1)
        {
            return 92;
        }
        pointerClick("settings");
        if (vm.kind != 5)
        {
            return 92;
        }
        bool accepted = false;
        vm.confirm(vm.t("confirm"), "Input regression", vm.t("ok"), [&] { accepted = true; });
        page->poll(0);
        pointerClick("images");
        if (!vm.modal() || vm.kind != 5 ||
            vm.node("promptView").propertyValue(UI_PROPERTY_VISIBILITY).integer != UI_VISIBLE)
        {
            return 93;
        }
        pointerClick("modalCancel");
        if (vm.modal() || accepted ||
            vm.node("promptView").propertyValue(UI_PROPERTY_VISIBILITY).integer != UI_COLLAPSED)
        {
            return 94;
        }
        pointerClick("containers");
        if (vm.kind != 0)
        {
            return 95;
        }
        if (inputTest)
        {
            return 0;
        }
        // Repeated stats/list updates arrive via App::post, inside the SDK dispatch scope.
        auto modelCount = [&] { return Json::parse(app.debugSnapshot()).at("models").size(); };
        auto baseline = modelCount();
        for (int i = 0; i < 35; ++i)
        {
            vm.post([&, i] {
                Rows rows;
                for (int n = 0; n < 16; ++n)
                    rows.push_back({std::to_string(i * 16 + n), {}, {}, {std::to_string(n)}});
                vm.projectTable.update(std::move(rows));
            });
            page->poll(0);
            vm.afterPoll();
            if (vm.modal())
            {
                return 57;
            }
        }
        vm.post([&] { vm.projectTable.update({}); });
        page->poll(0);
        vm.afterPoll();
        if (modelCount() != baseline)
            return 58;
        auto bounds = [&](S id) {
            auto tree = Json::parse(app.debugSnapshot());
            for (auto &n : tree.at("nodes"))
                if (n["fleckId"] == id)
                    return n.at("bounds").get<std::array<int, 4>>();
            throw std::runtime_error(id);
        };
        auto rect = bounds("main");
        auto portCell = [&] { return vm.node("main").child(UI_VISUAL_TREE, 0).child(UI_VISUAL_TREE, 0)
                                     .child(UI_VISUAL_TREE, 6); };
        auto initialPortEdge = portCell().toWindow({}).x;
        if (portCell().text() != "127.0.0.1:8080->80/tcp" || vm.portColumnWidth < 220)
            return 82;
        vm.clientWidth = 1748;
        resizeHost(1748, 800, 96);
        vm.updatePortWidth();
        paint("wide-ports");
        if (portCell().toWindow({}).x != initialPortEdge || vm.portColumnWidth <= 220)
            return 83;
        vm.clientWidth = 1280;
        resizeHost(1280, 800, 96);
        vm.updatePortWidth();
        paint("normal-ports");
        auto adaptive = [&](const S &id, std::array<int, 4> expected) {
            auto tree = Json::parse(app.debugSnapshot());
            for (const auto &n : tree.at("nodes"))
                if (n.at("fleckId") == id)
                    for (const auto &p : n.at("properties"))
                        if (p.at("name") == "CornerRadius")
                            return p.value("cornerMode", "") == "Adaptive" && p.contains("parentRadius") &&
                                   p.at("effectiveValue") == expected;
            return false;
        };
        if (!adaptive("collapse", {6, 6, 4, 4}) || !adaptive("refresh", {4, 6, 6, 4}) ||
            !adaptive("mainHead", {3, 3, 0, 0}))
            return 63;
        auto footer = bounds("statusCard");
        for (auto id : {"notice", "appVersion", "version"})
        {
            auto label = bounds(id);
            if (label[1] + label[3] != footer[1] + footer[3])
                return 36;
        }
        auto appVersion = bounds("appVersion"), engineVersion = bounds("version");
        if (vm.node("appVersion").text() != "app v" WSLC_DESKTOP_VERSION ||
            vm.node("version").text() != "wslc 3.0.5.0" || engineVersion[2] <= engineVersion[0] ||
            appVersion[2] <= appVersion[0] || appVersion[2] > engineVersion[0] ||
            engineVersion[2] >= footer[2])
            return 36;
        auto checkHeader = [&](S grid, S head, S rule) {
            auto g = bounds(grid), h = bounds(head), r = bounds(rule);
            return h[0] == g[0] && h[2] == g[2] && h[1] == g[1] && r[0] == g[0] && r[2] == g[2] &&
                   r[3] == h[3] && r[3] > r[1];
        };
        if (!checkHeader("main", "mainHead", "mainRule"))
            return 37;
        if (!editText("filter", "redis"))
            return 89;
        paint("resource-filtered");
        if (vm.view.resourceSearch.get() != "redis" || vm.list.rows.size() != 1 ||
            vm.node("main").child(UI_VISUAL_TREE, 0).text() != "b123456789000")
            return 90;
        if (!editText("filter", ""))
            return 89;
        paint("resource-filter-cleared");
        if (vm.list.rows.size() != 2)
            return 90;
        if (!vm.click(rect[0] + 70, rect[1] + 12, false))
            return 6;
        paint("sort");
        if (!vm.click(rect[0] + 70, rect[1] + 42, false))
            return 3;
        paint("detail");
        if (vm.list.focus != "b123456789000")
            return 4;
        // Drive the same window procedure as the native app, without moving the user's pointer.
        auto split = bounds("splitter");
        auto count = bounds("count");
        auto before = bounds("detail");
        int x = split[0] + 20, y = (split[1] + split[3]) / 2;
        if (count[3] - count[1] < 28 || count[3] > split[1] || !vm.onSplitter({x, y}) ||
            vm.onSplitter({x, count[1] + 5}))
            return 21;
        HWND target = CreateWindowExW(0, L"STATIC", nullptr, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                      GetModuleHandleW(nullptr), nullptr);
        if (!target || !SetWindowSubclass(target, windowProc, 1, (DWORD_PTR)&vm))
            return 22;
        vm.hwnd = target;
        for (UINT dpi : {96u, 144u, 192u})
        {
            setWindowIcons(target, dpi);
            for (auto kind : {ICON_SMALL, ICON_BIG})
            {
                auto icon = reinterpret_cast<HICON>(SendMessageW(target, WM_GETICON, kind, dpi));
                ICONINFO info{};
                if (!icon || !GetIconInfo(icon, &info))
                    return 68;
                BITMAP bitmap{};
                GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap);
                DeleteObject(info.hbmColor);
                DeleteObject(info.hbmMask);
                if (bitmap.bmWidth != GetSystemMetricsForDpi(kind == ICON_SMALL ? SM_CXSMICON : SM_CXICON, dpi))
                    return 69;
            }
        }
        const int delta = MulDiv(48, GetDpiForWindow(target), 96);
        SendMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        SendMessageW(target, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x, y - delta));
        paint("drag");
        if (!vm.dragging || abs(bounds("detail")[1] - before[1] + 48) > 1)
            return 23;
        SendMessageW(target, WM_KEYDOWN, VK_ESCAPE, 0);
        paint("cancel-drag");
        if (vm.dragging || GetCapture() == target || bounds("detail") != before)
            return 24;
        SendMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        SendMessageW(target, WM_LBUTTONUP, 0, MAKELPARAM(x, y + delta));
        DestroyWindow(target);
        vm.hwnd = nullptr;
        paint("resized");
        auto resized = bounds("detail");
        if (vm.dragging || abs(resized[1] - before[1] - 48) > 1)
            return 25;
        vm.action("max");
        paint("maximized");
        if (vm.onSplitter({x, y}) || bounds("detail") != bounds("workspace"))
            return 26;
        vm.action("max");
        paint("restored");
        if (bounds("detail") != resized)
            return 27;
        vm.detailHeight = before[3] - before[1];
        auto offset = [&](S id) {
            double x = 0, y = 0;
            sunfleck::detail::check(ui_scroll_get_offset(vm.node(id).nativeHandle(), &x, &y));
            return y;
        };
        auto logTest = [&](bool appLog) {
            S view = appLog ? "appLogScroll" : "containerScroll";
            S toggle = appLog ? "followApp" : "followContainer";
            auto append = [&](int count) {
                for (int i = 0; i < count; ++i)
                {
                    S line = "Request completed   ·   " + std::to_string(i);
                    if (appLog)
                        vm.cli.log.append("[INFO]   " + line);
                    else
                        vm.output += line + "\n";
                }
                if (appLog)
                    vm.renderLog();
                else
                    vm.tickView();
                paint(appLog ? "app-follow" : "container-follow");
            };
            append(100);
            double first = offset(view);
            if (first < 100 || first > 10000 || !vm.node(toggle).value())
                return false;
            vm.action(toggle);
            vm.node(view).scrollTo(0, 42);
            append(5);
            if (std::abs(offset(view) - 42) > 1 || vm.node(toggle).value())
                return false;
            vm.action(toggle);
            paint(view + "-resumed");
            return offset(view) > first;
        };
        vm.tab = "logs";
        vm.logging = true;
        vm.logBuffer = std::make_shared<Desktop::LogBuffer>();
        for (int i = 0; i < 2048; ++i)
            vm.logBuffer->push(std::to_string(i));
        vm.tick();
        if (!vm.output.ends_with("2047\n"))
            return 62;
        vm.output.clear();
        vm.nextTick = {};
        vm.layout();
        if (!logTest(false))
            return 59;
        vm.logging = false;
        vm.list.select("a123456789000", false);
        auto id = vm.list.focus;
        vm.stats[id] = Json{
            {"CPUPerc", "14.30%"},         {"MemPerc", "32.10%"},         {"MemUsage", "328.7 MiB / 1 GiB"},
            {"NetIO", "12.4 MB / 3.2 MB"}, {"BlockIO", "1.5 GB / 96 MB"}, {"PIDs", "9"}};
        vm.sampledAt = "16:41:47";
        vm.history[id + "/CPUPerc"] = {1, 2, 6, 2, 11, 8, 4,  3,  21, 19, 10, 12,
                                       5, 8, 3, 7, 4,  9, 15, 18, 9,  11, 8,  14.3};
        vm.history[id + "/MemPerc"] = {21, 22, 21, 22, 22, 24, 24, 24, 25, 25, 28, 28,
                                       27, 27, 28, 27, 27, 28, 29, 29, 29, 31, 32, 32.1};
        vm.display();
        vm.detail("stats");
        paint("stats");
        if (vm.node("cpuValue").text() != "14.30%" || bounds("cpuChart")[3] <= bounds("cpuChart")[1])
            return 60;
        vm.config["theme"] = 2;
        vm.translate();
        paint("stats-dark");
        resizeHost(1440, 960, 144);
        vm.fitHeight(640);
        paint("stats-dpi150");
        resizeHost(1280, 800, 96);
        vm.fitHeight(800);
        vm.config["theme"] = 1;
        vm.translate();
        vm.list.select("b123456789000", false);
        vm.tab = "files";
        vm.folder.id = vm.list.focus;
        vm.folder.path = "/";
        vm.folder.files = {{"/etc", "dir", "drwxr-xr-x", "2026-12-16"},
                           {"/config.json", "file", "-rw-r--r--", "2026-12-16", "", 124}};
        vm.folder.files.push_back({"/current", "link", "lrwxrwxrwx", "2026-12-16", "etc"});
        vm.view.filePath.set("/");
        vm.notice(vm.t("ready"));
        vm.fileRows();
        paint("files");
        vm.total = vm.success = 1;
        vm.tasks = "Uploaded sample.txt\n";
        vm.action("jobs");
        paint("file-transfers");
        auto closeTransfers = bounds("closeTransfers");
        auto cancelAll = bounds("cancelAll");
        if (closeTransfers[2] - closeTransfers[0] > 100 || cancelAll[2] - cancelAll[0] > 120)
            return 84;
        vm.action("closeTransfers");
        if (vm.panel || vm.tasks.empty())
            return 85;
        vm.action("jobs");
        vm.action("clearTransfers");
        if (vm.panel || !vm.tasks.empty() || vm.total || vm.success)
            return 86;
        paint("files-restored");
        auto fileTree = Json::parse(app.debugSnapshot());
        std::set<S> symbols;
        for (auto &n : fileTree.at("nodes"))
        {
            if (n["type"] == "TextBlock" && n["fleckId"] == "")
                symbols.insert(n["text"].get<S>());
        }
        if (!symbols.contains("\ue8b7") || !symbols.contains("\ue8a5") || !symbols.contains("\ue71b"))
            return 14;
        auto fileBounds = bounds("fileGrid");
        if (!vm.click(fileBounds[0] + 80, fileBounds[1] + 12, false))
            return 9;
        paint("fileSort");
        if (!vm.click(fileBounds[0] + 80, fileBounds[1] + 42, false))
            return 10;
        paint("filePick");
        if (vm.files.focus != "/config.json")
            return 11;
        auto collapse = bounds("collapseGlyph");
        for (auto event : {UI_POINTER_DOWN, UI_POINTER_UP})
            ui_host_pointer(app.nativeHandle(), event, collapse[0] + 15, collapse[1] + 12);
        paint("collapsed");
        if (!vm.config.value("collapsed", false))
            return 64;
        vm.config["theme"] = 2;
        vm.config["zh"] = false;
        vm.translate();
        vm.notice(vm.t("ready"));
        if (vm.t("files") != "Files")
            return 15;
        paint("compact");
        if (!adaptive("collapse", {6, 6, 4, 4}) || !adaptive("fileHead", {3, 3, 0, 0}))
            return 65;
        vm.action("collapse");
        vm.config["theme"] = 1;
        vm.config["zh"] = true;
        vm.translate();
        vm.notice(vm.t("ready"));
        if (vm.t("files") != "文件")
            return 16;
        for (auto name : {L"THIRD_PARTY", L"SUNFLECK_MIT", L"JSON_MIT", L"ARCHIVE_COPY", L"ZLIB_COPY"})
            if (embeddedText(name).empty())
                return 17;
        {
            resizeHost(1440, 960, 144);
            vm.fitHeight(640);
            paint("dpi150");
            if (!adaptive("refresh", {4, 6, 6, 4}) || !adaptive("fileHead", {3, 3, 0, 0}))
                return 66;
            if (!checkHeader("fileGrid", "fileHead", "fileRule") ||
                !vm.node("fileGridBars").childCount(UI_VISUAL_TREE))
                return 38;
            auto gap = bounds("splitter");
            auto label = bounds("count");
            if (label[3] - label[1] < 42 || label[3] > gap[1] || !vm.onSplitter({gap[0] + 40, gap[1] + 8}))
                return 28;
            resizeHost(1280, 800, 96);
            vm.fitHeight(800);
        }
        vm.cache[0].clear();
        vm.display();
        paint("empty");
        auto doc = Json::parse(app.debugSnapshot());
        bool empty = false;
        for (auto &row : doc["nodes"])
            if (row["fleckId"] == "main")
                empty = row["items"]["count"] == 0;
        if (!empty || !vm.tab.empty() || vm.list.current())
            return 2;
        vm.kind = 1;
        vm.columns();
        vm.cache[1] = parseRows(1, R"({"ID":"same","Repository":"demo","Tag":"red"}
{"ID":"same","Repository":"demo","Tag":"blue"})");
        vm.display();
        paint("tags");
        vm.list.select("same|demo:red", false);
        vm.detail("overview");
        auto images = bounds("main");
        ui_host_pointer(app.nativeHandle(), UI_POINTER_MOVE, images[0] + 80, images[1] + 76);
        paint("image-detail");
        auto canvas = vm.node("mainBars");
        if (!vm.hoverRow || canvas.childCount(UI_VISUAL_TREE) != 1)
            return 39;
        vm.list.select("same|demo:blue", true);
        vm.layout();
        paint("multi-select");
        if (canvas.childCount(UI_VISUAL_TREE) != 2 ||
            canvas.child(UI_VISUAL_TREE, 1).toWindow({}).y <= canvas.child(UI_VISUAL_TREE, 0).toWindow({}).y)
            return 40;
        vm.list.select("same|demo:red", false);
        vm.cache[1].erase(vm.cache[1].begin());
        vm.display();
        paint("remaining");
        if (vm.list.current() || vm.list.rows.size() != 1 || vm.list.rows.front().target != "demo:blue")
            return 7;
        vm.cache[1].clear();
        vm.display();
        paint("no-tags");
        if (vm.list.source.itemCount())
            return 8;
        vm.kind = 0;
        vm.columns();
        vm.enterForm("run");
        paint("run");
        vm.action("dismiss");
        auto settings = bounds("settings");
        ui_host_pointer(app.nativeHandle(), UI_POINTER_DOWN, settings[0] + 18, settings[1] + 18);
        ui_host_pointer(app.nativeHandle(), UI_POINTER_UP, settings[0] + 18, settings[1] + 18);
        paint("settings");
        if (vm.kind != 5)
            return 5;
        auto clickLicense = [&](S name) {
            auto b = bounds("licenses");
            for (auto action : {UI_POINTER_DOWN, UI_POINTER_UP})
                ui_host_pointer(app.nativeHandle(), action, b[2] - 17, (b[1] + b[3]) / 2);
            paint(name);
        };
        auto licenseVisible = [&] {
            return vm.node("licensePanel").propertyValue(UI_PROPERTY_VISIBILITY).integer == UI_VISIBLE;
        };
        clickLicense("licenses");
        if (!licenseVisible() || vm.node("licenseSummary").text() != embeddedText(L"THIRD_PARTY") ||
            vm.node("sunfleckLicense").text() != embeddedText(L"SUNFLECK_MIT") ||
            vm.node("jsonLicense").text() != embeddedText(L"JSON_MIT") ||
            vm.node("archiveLicense").text() != embeddedText(L"ARCHIVE_COPY") ||
            vm.node("zlibLicense").text() != embeddedText(L"ZLIB_COPY"))
            return 19;
        clickLicense("licenses-closed");
        if (licenseVisible() || vm.node("licenses").value())
            return 31;
        clickLicense("licenses-reopened");
        if (!licenseVisible() || !vm.node("licenses").value())
            return 32;
        auto previousLanguage = vm.node("licenses").text();
        vm.action("language");
        if (vm.node("licenses").text() == previousLanguage)
            return 20;
        vm.config["theme"] = 1;
        vm.action("theme");
        paint("dark");
        if (!licenseVisible())
            return 33;
        vm.action("close");
        if (licenseVisible())
            return 34;
        vm.action("appLogs");
        if (vm.node("runtimeLogView").propertyValue(UI_PROPERTY_VISIBILITY).integer != UI_VISIBLE)
            return 35;
        vm.cli.log.append(
            "[CMD]   wslc container list --format json --no-trunc --all   ·   32 ms   ·   exit 0");
        vm.cli.log.append("[CMD]   [Compose web-stack / up]   wslc container start abc123   ·   85 ms   ·   "
                          "[ERROR] exit 1   ·   WSAEADDRINUSE");
        vm.tick();
        paint("logs-dark");
        if (vm.node("runtimeLog").text().find("WSAEADDRINUSE") == S::npos)
            return 51;
        vm.action("logErrors");
        if (vm.node("runtimeLog").text().find("container list") != S::npos ||
            vm.node("runtimeLog").text().find("web-stack") == S::npos)
            return 52;
        vm.action("logErrors");
        if (!editText("logSearch", "WEB-stack"))
            return 53;
        paint("runtime-log-filtered");
        if (vm.node("runtimeLog").text().find("container list") != S::npos ||
            vm.node("runtimeLog").text().find("web-stack") == S::npos)
            return 53;
        vm.view.applicationLogSearch.set("");
        vm.config["theme"] = 1;
        vm.config["zh"] = true;
        vm.translate();
        vm.notice(vm.t("ready"));
        vm.renderLog();
        paint("runtime-log");
        if (!logTest(true))
            return 61;
        vm.action("logClear");
        if (!vm.node("runtimeLog").text().empty() || !vm.cli.log.snapshot().empty())
            return 54;
        vm.action("projects");
        paint("projects-empty");
        compose::Project demo;
        demo.name = "web-stack";
        demo.owner = "sample";
        demo.paths = {R"(D:\Projects\web-stack\compose.yaml)"};
        compose::Service redis, web;
        redis.key = "redis";
        redis.name = "web-stack-redis-1";
        redis.image = "redis:7";
        redis.networks = {"web-stack_default"};
        web.key = "web";
        web.name = "web-stack-web-1";
        web.image = "nginx:alpine";
        web.ports = {"8080:80"};
        web.dependencies["redis"] = "service_started";
        web.networks = redis.networks;
        demo.services = {redis, web};
        compose::Service metrics;
        metrics.key = "metrics";
        metrics.name = "web-stack-metrics-1";
        metrics.image = "metrics:latest";
        metrics.profiles = {"debug"};
        demo.inactiveServices = {metrics};
        vm.projects = {demo};
        vm.cache[0] = parseRows(
            0,
            R"({"ID":"ace123abc456","Names":"web-stack-redis-1","Image":"redis:7","State":"running","Status":"Up 3 minutes","Labels":"io.wslcdesktop.owner=sample,com.docker.compose.service=redis,com.docker.compose.project=web-stack"})");
        vm.projectRows();
        paint("projects");
        if (!adaptive("projectHead", {3, 3, 0, 0}))
            return 67;
        auto projectInfo = vm.node("projectInfo").text();
        if (vm.projectTable.rows.size() != 4 || vm.projectTable.rows.back().name != "metrics" ||
            vm.projectTable.rows.back().cells[1] != vm.t("profileDisabled") ||
            projectInfo.find(vm.t("profileDisabled")) == S::npos ||
            projectInfo.find("profiles   debug") == S::npos)
            return 88;
        auto pixelColor = [&](ui_point point) -> uint32_t {
            uint32_t width = 0, height = 0;
            auto pixels = ui_app_pixels(app.nativeHandle(), &width, &height);
            if (!pixels || point.x < 0 || point.y < 0 || point.x >= width || point.y >= height)
                return 0;
            auto rgb = pixels + 4 * (size_t(point.y) * width + size_t(point.x));
            return (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
        };
        auto checkProjectColors = [&](uint32_t barColor, uint32_t inactiveColor) {
            auto projectGrid = vm.node("projectGrid");
            auto selected = projectGrid.child(UI_VISUAL_TREE, 0);
            auto inactive = projectGrid.child(UI_VISUAL_TREE, 3);
            return pixelColor(selected.toWindow({-1, 14})) == barColor &&
                   pixelColor(selected.toWindow({1, 14})) == barColor &&
                   pixelColor(inactive.toWindow({12, 14})) == inactiveColor;
        };
        if (!checkProjectColors(0x0f60aa, 0xffefce))
            return 89;
        vm.config["theme"] = 2;
        vm.translate();
        paint("projects-dark");
        if (!checkProjectColors(0x90caff, 0x44351f))
            return 90;
        vm.config["theme"] = 1;
        vm.translate();
        paint("projects-restored");
        auto grid = bounds("projectGrid");
        auto press = [&](S id) {
            auto b = bounds(id);
            for (auto event : {UI_POINTER_DOWN, UI_POINTER_UP})
                ui_host_pointer(app.nativeHandle(), event, (b[0] + b[2]) / 2, (b[1] + b[3]) / 2);
        };
        // Exercise the project log toggle while other project actions are disabled.
        vm.actions = true;
        vm.projectJob = "logs";
        vm.projectLayout();
        S projectLines;
        for (int i = 0; i < 100; ++i)
            projectLines += "[web] Request " + std::to_string(i) + "\n";
        vm.appendProjectOutput(projectLines);
        paint("project-follow");
        auto projectEnd = offset("projectScroll");
        if (projectEnd < 100 || !vm.node("followProject").value())
            return 78;
        press("followProject");
        paint("project-follow-off");
        vm.node("projectScroll").scrollTo(0, 42);
        vm.appendProjectOutput("[redis] Ready\n[web] Connected\n");
        paint("project-reading");
        if (vm.followProject || std::abs(offset("projectScroll") - 42) > 1 ||
            !vm.node("projectInfo").text().ends_with("[web] Connected\n"))
            return 79;
        press("followProject");
        paint("project-resumed");
        if (!vm.followProject || offset("projectScroll") <= projectEnd)
            return 80;
        vm.actions = false;
        vm.projectJob.clear();
        vm.projectOutput.clear();
        vm.projectLayout();
        paint("project-summary");
        if (vm.node("followProject").propertyValue(UI_PROPERTY_VISIBILITY).integer != UI_COLLAPSED ||
            offset("projectScroll") != 0)
            return 81;
        auto resultBounds = bounds("projectInfo");
        const int selectionY = resultBounds[1] + 10;
        ui_host_pointer(app.nativeHandle(), UI_POINTER_DOWN, resultBounds[0] + 8, selectionY);
        ui_host_pointer(app.nativeHandle(), UI_POINTER_MOVE, resultBounds[0] + 72, selectionY);
        ui_host_pointer(app.nativeHandle(), UI_POINTER_UP, resultBounds[0] + 72, selectionY);
        ui_host_text_state selection{};
        selection.struct_size = sizeof(selection);
        selection.version = 1;
        if (!vm.resultHasFocus() || ui_host_text_read(app.nativeHandle(), &selection) != UI_OK ||
            !selection.multiline || selection.selection_end <= selection.selection_start)
            return 87;
        press("cp_up");
        paint("modal-deploy");
        auto coversClient = [&](int width, int height) {
            return bounds("modalBackdrop") == std::array<int, 4>{0, 0, width, height};
        };
        if (!coversClient(1280, 800) || bounds("projectGrid") != grid)
            return 55;
        resizeHost(1440, 960, 144);
        paint("modal-dpi150");
        if (!coversClient(1440, 960))
            return 56;
        resizeHost(1280, 800, 96);
        paint("modal-restored");
        if (!vm.modal() || vm.node("modalMessage").text().find("compose.yaml") != S::npos ||
            vm.node("modalMessage").text().find("nginx") != S::npos ||
            vm.click(grid[0] + 44, grid[1] + 42, false))
            return 45;
        press("settings");
        paint("modal-blocked");
        if (vm.kind != 6 || !vm.modal())
            return 46;
        press("modalCancel");
        paint("modal-closed");
        if (vm.modal() || vm.actions)
            return 47;
        vm.problem("127.0.0.1:5432/tcp   ·   WSAEADDRINUSE\nMore details", vm.t("projectFailed"));
        paint("modal-error");
        if (!vm.noticeFailed || vm.node("notice").text().find("More details") != S::npos)
            return 48;
        press("modalAccept");
        paint("status-error");
        if (vm.modal())
            return 49;
        vm.notice(vm.t("ready"));
        bool resolved = false;
        vm.prompt({vm.t("conflict"), "/etc/settings.json", vm.t("replace"),
                   [&](Choice c, bool all) { resolved = c == Choice::Rename && all; }, true});
        paint("modal-conflict");
        press("modalAll");
        press("modalRename");
        paint("modal-resolved");
        if (!resolved || vm.modal() || vm.noticeFailed)
            return 50;
        if (vm.projectTable.rows.size() != 4 || vm.projectTable.rows[0].cells[2] != "1 / 2" ||
            !vm.click(grid[0] + 44, grid[1] + 42, false))
            return 41;
        paint("projects-folded");
        if (vm.projectTable.rows.size() != 1)
            return 42;
        vm.projectSelect(demo.paths.front());
        vm.action("containers");
        // Inspect the very first frame, before decorateRows can mask native DataGrid selection.
        auto main = vm.node("main");
        auto rowColor = [&](uint32_t index) -> uint32_t {
            return pixelColor(main.child(UI_VISUAL_TREE, index).toWindow({12, 14}));
        };
        auto firstFrame = [&] {
            page->poll(0);
            vm.afterPoll();
            return rowColor(0) == 0xf7f9fb;
        };
        if (!firstFrame())
            return 70;
        paint("back-containers");
        if (vm.kind != 0 || vm.list.rows.size() != 2)
            return 43;
        auto groupId = main.child(UI_VISUAL_TREE, 0).debugId();
        auto groupItem = vm.list.source.item(0);
        auto serviceId = main.child(UI_VISUAL_TREE, 1).debugId();
        auto key = vm.cache[0].front().key;
        vm.hoverRow = serviceId;
        vm.decorateRows();
        vm.post([&] {
            vm.stats[key] = {{"CPUPerc", "7.25%"}, {"MemUsage", "26 MiB"}};
            vm.display();
        });
        if (!firstFrame() || main.child(UI_VISUAL_TREE, 0).debugId() != groupId ||
            main.child(UI_VISUAL_TREE, 1).debugId() != serviceId || rowColor(1) != 0xe1effe)
            return 71;
        auto cells = main.child(UI_VISUAL_TREE, 1).child(UI_VISUAL_TREE, 0);
        if (cells.child(UI_VISUAL_TREE, 4).text() != "7.25%" ||
            cells.child(UI_VISUAL_TREE, 5).text() != "26 MiB")
            return 72;
        vm.hoverRow = 0;
        vm.list.select(key, false);
        vm.decorateRows();
        auto reordered = vm.list.rows;
        std::swap(reordered[0], reordered[1]);
        reordered.insert(reordered.begin(), {"temporary", {}, {}, {"temporary"}});
        vm.list.update(std::move(reordered));
        // Growing the viewport can recycle the last visual. Its collection identity must survive.
        if (!firstFrame() || vm.list.source.item(2) != groupItem || rowColor(1) != 0xcde6ff ||
            main.child(UI_VISUAL_TREE, 1).debugId() != serviceId || vm.list.focus != key)
            return 73;
        vm.display();
        if (!firstFrame() || vm.list.source.item(0) != groupItem || rowColor(1) != 0xcde6ff ||
            main.child(UI_VISUAL_TREE, 1).debugId() != serviceId || vm.list.focus != key)
            return 74;
        vm.select(false, "group:web-stack", false, false, false);
        if (vm.list.rows.size() != 1 || vm.list.current())
            return 44;
        vm.config["theme"] = 2;
        vm.translate();
        Rows many;
        for (int i = 0; i < 80; ++i)
            many.push_back({std::to_string(i), {}, {}, {std::to_string(i)}});
        vm.list.update(many);
        page->poll(0);
        vm.afterPoll();
        if (rowColor(0) != 0x2d2d2d)
            return 75;
        auto origin = main.toWindow({50, 80});
        ui_host_scroll(app.nativeHandle(), int(origin.x), int(origin.y), 340);
        paint("scrolled");
        auto visible = main.child(UI_VISUAL_TREE, 2);
        auto visibleId = visible.debugId();
        auto visibleY = visible.toWindow({}).y;
        if (visible.text() == "2")
            return 76;
        many.at(std::stoul(visible.text())).cells[0] = "updated";
        vm.list.update(std::move(many));
        page->poll(0);
        vm.afterPoll();
        visible = main.child(UI_VISUAL_TREE, 2);
        if (visible.debugId() != visibleId || visible.toWindow({}).y != visibleY ||
            visible.child(UI_VISUAL_TREE, 0).child(UI_VISUAL_TREE, 1).text() != "updated")
            return 77;
        return 0;
    }
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND window, LPARAM ptr) -> BOOL {
            wchar_t cls[128]{};
            GetClassNameW(window, cls, 128);
            if (std::wstring_view(cls) == L"SunfleckPreview" && !GetWindow(window, GW_OWNER))
            {
                *reinterpret_cast<HWND *>(ptr) = window;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&vm.hwnd);
    if (!vm.hwnd || !SetWindowSubclass(vm.hwnd, windowProc, 1, (DWORD_PTR)&vm))
        throw std::runtime_error("WSLC Desktop window");
    setWindowIcons(vm.hwnd, GetDpiForWindow(vm.hwnd));
    RECT client{};
    GetClientRect(vm.hwnd, &client);
    vm.clientWidth = MulDiv(client.right, 96, GetDpiForWindow(vm.hwnd));
    vm.fitHeight(MulDiv(client.bottom, 96, GetDpiForWindow(vm.hwnd)));
    vm.updatePortWidth();
    if (smoke && initial)
    {
        RECT actual{};
        if (!GetWindowRect(vm.hwnd, &actual) || !EqualRect(&actual, &*initial))
            return 30;
    }
    auto deadline = Clock::now() + 20s;
    while (page->poll(60) != UI_EXITED)
    {
        vm.afterPoll();
        if (smoke)
        {
            if (Clock::now() > deadline)
                return 12;
            if (!vm.coordinators[0].active && !vm.coordinators[1].active)
            {
                if (vm.kind == 0)
                {
                    vm.action("images");
                }
                else if (vm.kind == 1)
                {
                    if (vm.list.rows.empty())
                        return 13;
                    vm.action("settings");
                }
                else
                    return 0;
            }
        }
        vm.decorateRows();
        vm.tick();
        if (auto err = page->takeError())
            std::rethrow_exception(err);
    }
    return 0;
}
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR args, int)
{
    bool test = S(args).starts_with("--test");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    OleInitialize(nullptr);
    int code = 1;
    try
    {
        code = run(test, S(args) == "--test-capture", S(args) == "--smoke", S(args) == "--test-input");
    }
    catch (std::exception &e)
    {
        if (test || S(args) == "--smoke")
            std::ofstream("test-error.txt") << e.what();
        else
            MessageBoxA(nullptr, e.what(), "WSLC Desktop", MB_ICONERROR);
    }
    OleUninitialize();
    return code;
}
