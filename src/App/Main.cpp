#include <ole2.h>
#include "App/Resources.h"
#include "App/Gallery.h"
#include "../../resources/Icon.h"
#include "ViewModels/Desktop.h"
#include <commctrl.h>
#include <windowsx.h>
#include <sunfleck/fleck_page.hpp>

std::unique_ptr<sunfleck::FleckPage<Desktop>> loadDesktopView(App &app, Desktop &model);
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
        // Keep result editors read-only while allowing native Ctrl+A and Ctrl+C.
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
        if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT)
        {
            POINT pt{};
            const bool client = GetCursorPos(&pt) && ScreenToClient(window, &pt);
            if (client && !vm.dragging && vm.onColumnDivider(pt))
            {
                SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                return TRUE;
            }
            if (vm.dragging || (client && vm.onSplitter(pt)))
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
                vm.fitClient(logicalWidth, logicalHeight);
            });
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
                    vm.commands.modalCancel();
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
    std::vector<char> line(w * 4);
    for (uint32_t y = 0; y < h; ++y)
    {
        const auto *src = pixels + size_t(y) * w * 4;
        for (uint32_t i = 0; i < w * 4; i += 4)
        {
            line[i] = char(src[i + 2]);
            line[i + 1] = char(src[i + 1]);
            line[i + 2] = char(src[i]);
            line[i + 3] = char(255);
        }
        out.write(line.data(), line.size());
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

static int run(bool test, bool capture, bool smoke, bool inputTest, bool measure, bool gallery)
{
    const auto started = measure ? Clock::now() : Clock::time_point{};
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
        Clock::time_point initialPaint;
        if (measure)
        {
            page->poll(0);
            initialPaint = Clock::now();
        }
        auto resizeHost = [&](uint32_t width, uint32_t height, uint32_t dpi) {
            sunfleck::detail::check(ui_host_resize(app.nativeHandle(), width, height, dpi));
            vm.hostDpi = dpi;
            vm.fitClient(MulDiv(width, 96, dpi), MulDiv(height, 96, dpi));
        };
        if (startupBounds(Json{{"rect", {1, 2, 0, 0}}}) || startupBounds(Json{{"rect", {"bad", 2, 3, 4}}}) ||
            startupBounds(Json{{"rect", {1, 2}}}))
            return 29;
        auto paint = [&](S name) {
            for (int i = 0; i < 3; i++)
            {
                page->poll(0);
                vm.syncColumnDividers();
            }
            if (auto err = page->takeError())
                std::rethrow_exception(err);
            if (capture || gallery)
            {
                dump(app, name);
                std::ofstream(name + ".json") << app.debugSnapshot();
            }
        };
        if (gallery)
        {
            renderGallery(vm, paint);
            return 0;
        }
        auto editText = [&](const char *id, std::string_view text) {
            if (ui_host_focus(app.nativeHandle(), 1) != UI_OK)
                return false;
            vm.node(id).focus();
            ui_host_text_state editor{sizeof(editor), 1};
            const auto size = static_cast<uint32_t>(text.size());
            const auto caret = static_cast<uint32_t>(wide(S(text)).size());
            return ui_host_text_read(app.nativeHandle(), &editor) == UI_OK && editor.active &&
                   ui_host_text_update(app.nativeHandle(), editor.session, editor.revision, text.data(), size, caret,
                                       caret, 0) == UI_OK;
        };
        vm.cache[0] = parseRows(
            0,
            R"({"ID":"a123456789000","Names":"web","Image":"nginx:alpine","State":"running","Status":"Up 5 minutes","Ports":"127.0.0.1:8080->80/tcp"}
{"ID":"b123456789000","Names":"redis","Image":"redis:7","State":"exited","Status":"Exited 0"})");
        vm.display();
        // The engine version is populated asynchronously after the first frame.
        page->poll(0);
        if (measure)
        {
            const auto populated = Clock::now();
            if (auto err = page->takeError())
                std::rethrow_exception(err);
            std::ofstream("startup-us.csv", std::ios::app)
                << std::chrono::duration_cast<std::chrono::microseconds>(initialPaint - started).count() << ','
                << std::chrono::duration_cast<std::chrono::microseconds>(populated - started).count() << '\n';
            return 0;
        }
        vm.post([&] { vm.view.engineVersion = "wslc 3.0.5.0"; });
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
                    rows.push_back({std::to_string(i * 16 + n), {}, {}, ProjectRow{std::to_string(n)}});
                vm.projectTable.update(std::move(rows));
            });
            page->poll(0);
            if (vm.modal())
            {
                return 57;
            }
        }
        // A changed payload with the same key must keep its native context and selection.
        auto &checkedProjects = vm.projectTable;
        const auto firstProject = checkedProjects.source.item(0);
        const auto firstModel = checkedProjects.source.itemModel(0);
        checkedProjects.select(firstProject.second, false);
        vm.post([&] {
            auto rows = checkedProjects.rows;
            std::get<ProjectRow>(rows.front().data).status = "Updated";
            checkedProjects.update(std::move(rows));
        });
        page->poll(0);
        if (checkedProjects.source.item(0) != firstProject || checkedProjects.source.itemModel(0) != firstModel ||
            checkedProjects.selection.itemCount() != 1 || checkedProjects.selection.itemModel(0) != firstModel ||
            std::get<ProjectRow>(checkedProjects.source[0]).status != "Updated")
            return 117;
        vm.post([&] { vm.projectTable.update({}); });
        page->poll(0);
        if (modelCount() != baseline || checkedProjects.selection.itemCount() || !checkedProjects.focus.empty())
            return 58;
        auto bounds = [&](S id) {
            auto tree = Json::parse(app.debugSnapshot());
            for (auto &n : tree.at("nodes"))
                if (n["fleckId"] == id)
                    return n.at("bounds").get<std::array<int, 4>>();
            throw std::runtime_error(id);
        };
        auto pixelColor = [&](ui_point point) -> uint32_t {
            uint32_t width = 0, height = 0;
            auto pixels = ui_app_pixels(app.nativeHandle(), &width, &height);
            point.x *= vm.pixelScale();
            point.y *= vm.pixelScale();
            if (!pixels || point.x < 0 || point.y < 0 || point.x >= width || point.y >= height)
                return 0;
            auto rgb = pixels + 4 * (size_t(point.y) * width + size_t(point.x));
            return (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
        };
        auto cellsOf = [](sunfleck::Node row) {
            auto visual = row.child(UI_VISUAL_TREE, 0);
            for (uint32_t i = 0; i < visual.childCount(UI_VISUAL_TREE); ++i)
            {
                auto layer = visual.child(UI_VISUAL_TREE, i);
                if (layer.childCount(UI_VISUAL_TREE) > 1)
                    return layer;
            }
            throw std::runtime_error("Missing DataGridCellsPresenter");
        };
        auto rect = bounds("containerGrid");
        auto dataCell = [&](sunfleck::Node row, uint32_t index) {
            return cellsOf(row).child(UI_VISUAL_TREE, index);
        };
        auto portCell = [&] { return dataCell(vm.node("containerGrid").child(UI_VISUAL_TREE, 0), 5); };
        auto initialPortEdge = portCell().toWindow({}).x;
        if (portCell().text() != "127.0.0.1:8080->80/tcp" || vm.portColumnWidth < 220 ||
            vm.node("containerGrid").columnWidth(5) != vm.portColumnWidth)
            return 82;
        resizeHost(1748, 800, 96);
        paint("wide-ports");
        if (portCell().toWindow({}).x != initialPortEdge || vm.portColumnWidth <= 220 ||
            vm.node("containerGrid").columnWidth(5) != vm.portColumnWidth)
            return 83;
        resizeHost(1280, 800, 96);
        paint("normal-ports");
        auto commandLayout = [&] {
            auto command = bounds("stop"), icon = bounds("stopGlyph"), title = bounds("title");
            const auto scale = vm.pixelScale();
            return command[0] >= title[2] && command[2] - command[0] < 105 * scale &&
                   command[2] - command[0] >= 60 * scale && command[3] - command[1] == 32 * scale &&
                   std::abs(icon[0] - command[0] - 12 * scale) <= 2 * scale &&
                   bounds("more")[2] < bounds("statusCard")[2];
        };
        if (!commandLayout() || rect[1] > 110 || vm.node("containerGrid").columnWidth(6) != 0 ||
            vm.node("containerGrid").columnWidth(7) != 0)
            return 63;
        vm.action("created");
        vm.action("id");
        paint("extra-columns");
        if (vm.node("containerGrid").columnWidth(6) < 160 || vm.node("containerGrid").columnWidth(7) < 108 ||
            dataCell(vm.node("containerGrid").child(UI_VISUAL_TREE, 0), 7).text() != "a12345678900")
            return 127;
        vm.action("created");
        vm.action("id");
        paint("default-columns");
        if (vm.node("containerGrid").columnWidth(6) || vm.node("containerGrid").columnWidth(7) ||
            vm.config.contains("width0_6") || vm.config.contains("width0_7"))
            return 128;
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
        if (!checkHeader("containerGrid", "mainHead", "mainRule"))
            return 37;
        if (!editText("filter", "redis"))
            return 89;
        paint("resource-filtered");
        if (vm.view.resourceSearch.value() != "redis" || vm.resourceTable().rows.size() != 1 ||
            vm.node("containerGrid").child(UI_VISUAL_TREE, 0).text() != "b123456789000")
            return 90;
        if (!editText("filter", ""))
            return 89;
        paint("resource-filter-cleared");
        if (vm.resourceTable().rows.size() != 2)
            return 90;
        auto gridClick = [&](int x, int y) {
            for (auto action : {UI_POINTER_DOWN, UI_POINTER_UP})
                sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), action, x, y));
        };
        gridClick(rect[0] + 70, rect[1] + 12);
        if (vm.config.value("sort0", -1) != 0)
            return 6;
        paint("sort");
        gridClick(rect[0] + 70, rect[1] + 42);
        paint("detail");
        if (vm.resourceTable().focus != "b123456789000")
            return 4;
        if (!vm.commands.canRemove() || vm.overviewJson || vm.output.find("redis:7") == S::npos)
            return 130;
        pointerClick("showJson");
        if (!vm.overviewJson || vm.output != vm.resourceTable().current()->raw.dump(2))
            return 131;
        pointerClick("showJson");
        if (vm.overviewJson || vm.output.find(vm.t("portsLabel")) == S::npos)
            return 132;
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
        auto selectResult = [&](const char *id, const S &expected) {
            vm.node(id).focus();
            auto host = app.nativeHandle();
            ui_host_text_state state{sizeof(state), 1};
            if (ui_host_text_read(host, &state) != UI_OK || !state.active || !state.multiline ||
                !vm.resultHasFocus() || std::string_view(state.text, state.text_size) != expected)
            {
                return false;
            }
            // The host takes UTF-8 bytes for text and UTF-16 positions for selection.
            const auto end = static_cast<uint32_t>(wide(expected).size());
            return ui_host_text_update(host, state.session, state.revision, expected.data(), state.text_size, 0, end, 0) == UI_OK &&
                   ui_host_text_read(host, &state) == UI_OK && state.selection_start == 0 && state.selection_end == end;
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
        vm.logBuffer->push(S("a\0b", 3));
        vm.logBuffer->push("bad \xff byte");
        for (int i = 0; i < 2048; ++i)
            vm.logBuffer->push(std::to_string(i));
        vm.tick();
        if (!vm.output.ends_with("2047\n"))
            return 62;
        // Render the burst before clearing it. The old auto-height TextBox
        // exceeded the renderer's 16 MP surface limit on this frame.
        vm.layout();
        paint("container-long-log");
        if (offset("containerScroll") < 10000 || vm.view.detailText.value() != vm.output ||
            vm.output.find("a\u2400b\nbad \ufffd byte\n") == S::npos)
        {
            throw std::runtime_error("Long container log did not reach the last line");
        }
        if (!selectResult("output", vm.output))
        {
            throw std::runtime_error("Long container log selection lost text");
        }
        vm.view.detailSearch = "2047";
        paint("container-log-filter");
        if (vm.view.detailText.value() != "2047\n" || !vm.output.ends_with("2047\n"))
        {
            throw std::runtime_error("Long log filtering changed the source");
        }
        vm.view.detailSearch = "";
        vm.output.clear();
        vm.nextTick = {};
        vm.layout();
        if (!logTest(false))
            return 59;
        vm.logging = false;
        vm.resourceTable().select("a123456789000", false);
        if (!vm.commands.terminal.canExecute() || vm.commands.canRemove() || vm.commands.start.canExecute())
            return 135;
        vm.resourceTable().select("b123456789000", true);
        if (vm.commands.terminal.canExecute() || vm.commands.canRemove() ||
            !vm.commands.start.canExecute() || !vm.commands.stop.canExecute())
            return 136;
        vm.resourceTable().select("a123456789000", false);
        auto id = vm.resourceTable().focus;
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
        paint("stats-dpi150");
        resizeHost(1280, 800, 96);
        vm.config["theme"] = 1;
        vm.translate();
        vm.resourceTable().select("b123456789000", false);
        vm.tab = "files";
        vm.folder.id = vm.resourceTable().focus;
        vm.folder.path = "/";
        vm.folderLoaded = Clock::now();
        vm.folder.files = {{"/etc", "dir", "drwxr-xr-x", "2026-12-16"},
                           {"/config.json", "file", "-rw-r--r--", "2026-12-16", "", 124}};
        vm.folder.files.push_back({"/current", "link", "lrwxrwxrwx", "2026-12-16", "etc"});
        vm.view.filePath = "/";
        vm.notice(vm.t("ready"));
        vm.folder.files.push_back({"/.env", "file"});
        vm.fileRows();
        if (vm.files.rows.size() != 4 || vm.files.rows.front().key != "/etc")
            throw std::runtime_error("Expected directories before files");
        vm.files.select("/.env", false);
        vm.action("hidden");
        if (vm.files.rows.size() != 3 || !vm.files.selection.empty() || !vm.files.focus.empty())
            throw std::runtime_error("Hidden file remained selected");
        // A return to the same container keeps its directory, selection and
        // history. Repeating a click must not cancel or start a directory read.
        const auto request = vm.navigation;
        vm.files.select("/config.json", false);
        vm.forward = {"/etc"};
        vm.detail("overview");
        if (vm.fileTargetReady() || vm.commands.canRead())
            return 137;
        vm.folderLoaded = Clock::now();
        vm.detail("files");
        vm.detail("files");
        if (vm.navigation != request || vm.reading || !vm.commands.canRead() ||
            vm.files.focus != "/config.json" || vm.forward != Args{"/etc"} ||
            vm.needsFolderRefresh(vm.folderLoaded + 1s) || !vm.needsFolderRefresh(vm.folderLoaded + 3s))
            return 138;
        vm.reading = true;
        vm.detail("files");
        if (vm.navigation != request || vm.commands.canRead() || vm.statsDue(vm.deferStatsUntil + 1s))
            return 139;
        vm.reading = false;
        if (vm.statsDue(vm.deferStatsUntil - 1s) || !vm.statsDue(vm.deferStatsUntil + 1s))
            return 140;
        vm.forward.clear();
        vm.files.select("/config.json", true);
        vm.layout();
        paint("files");
        vm.previewOpen = true;
        vm.previewText = S(4096, '\n') + "last \"line\" 文件\n";
        vm.tickView();
        vm.layout();
        paint("long-preview");
        vm.node("previewScroll").scrollTo(0, 1000000);
        paint("long-preview-end");
        if (offset("previewScroll") < 10000 || !selectResult("preview", vm.previewText))
        {
            throw std::runtime_error("Long preview lost its final line");
        }
        vm.action("hidePreview");
        vm.previewText.clear();
        vm.tickView();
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
        gridClick(fileBounds[0] + 80, fileBounds[1] + 12);
        if (vm.config.value("sort4", -1) != 0)
            return 9;
        paint("fileSort");
        gridClick(fileBounds[0] + 80, fileBounds[1] + 42);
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
        if (!commandLayout() || !checkHeader("fileGrid", "fileHead", "fileRule"))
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
            paint("dpi150");
            if (portCell().toWindow({vm.portColumnWidth, 0}).x > vm.clientWidth ||
                vm.view.restartVisibility.value() != UI_COLLAPSED ||
                vm.view.statusVersionsVisibility.value() != UI_COLLAPSED)
                return 129;
            if (!commandLayout())
                return 66;
            if (!checkHeader("fileGrid", "fileHead", "fileRule") ||
                pixelColor(vm.node("fileGrid").child(UI_VISUAL_TREE, 0).toWindow({2, 14})) != 0x0f60aa)
                return 38;
            auto gap = bounds("splitter");
            auto label = bounds("count");
            if (label[3] - label[1] < 42 || label[3] > gap[1] || !vm.onSplitter({gap[0] + 40, gap[1] + 8}))
                return 28;
            resizeHost(1280, 800, 96);
        }
        // A retained directory may not follow the focused row to another container.
        vm.detail("overview");
        vm.containers.select("a123456789000", false);
        vm.detail("overview");
        if (!vm.folder.id.empty() || !vm.files.rows.empty() || vm.fileTargetReady() ||
            vm.navigation == request)
            return 141;
        vm.cache[0].clear();
        vm.display();
        paint("empty");
        auto doc = Json::parse(app.debugSnapshot());
        bool empty = false;
        for (auto &row : doc["nodes"])
            if (row["fleckId"] == "containerGrid")
                empty = row["items"]["count"] == 0;
        if (!empty || !vm.tab.empty() || vm.resourceTable().current() || !vm.folder.id.empty() ||
            !vm.files.rows.empty() || vm.commands.canUpload() || vm.commands.canRead())
            return 2;
        // A resource switch must change both the column template and its typed collection.
        vm.kind = 2;
        vm.cache[2] = parseRows(2, R"({"Name":"database_sjbg_api_pgdata","Driver":"local","Scope":"local","Mountpoint":"/var/lib/docker/volumes/database_sjbg_api_pgdata/_data"})");
        vm.display();
        paint("volumes");
        auto volumes = vm.node("volumeGrid");
        auto singleLine = [](sunfleck::Node cell) {
            return cell.propertyValue(UI_PROPERTY_TEXT_WRAPPING).integer == UI_TEXT_NO_WRAP &&
                   cell.propertyValue(UI_PROPERTY_TEXT_TRIMMING).integer == UI_TEXT_TRIM_CHARACTER_ELLIPSIS;
        };
        auto volume = volumes.child(UI_VISUAL_TREE, 0);
        auto mount = dataCell(volume, 3);
        if (mount.text() != "/var/lib/docker/volumes/database_sjbg_api_pgdata/_data" ||
            !singleLine(mount) || !singleLine(dataCell(volume, 0)))
            return 98;
        auto dragColumn = [&](sunfleck::Node grid, double edge, int delta) {
            auto origin = grid.toWindow({edge, 14});
            int x = int(std::round(origin.x * vm.pixelScale()));
            int y = int(std::round(origin.y * vm.pixelScale()));
            if (!vm.onColumnDivider({x, y}))
                throw std::runtime_error("Missing column divider");
            int end = x + int(std::round(delta * vm.pixelScale()));
            sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), UI_POINTER_DOWN, x, y));
            sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), UI_POINTER_MOVE, end, y));
            sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), UI_POINTER_UP, end, y));
            page->poll(0);
        };
        dragColumn(volumes, volumes.columnWidth(0) + volumes.columnWidth(1), 54);
        if (vm.config.value("width2_1", 0.) != 184 || vm.config.contains("sort2"))
            return 99;
        vm.kind = 3;
        vm.cache[3] = parseRows(3, R"({"ID":"0123456789abcdef","Name":"bridge","Driver":"bridge","IPv4":"true"})");
        vm.display();
        paint("networks");
        if (dataCell(vm.node("networkGrid").child(UI_VISUAL_TREE, 0), 4).text() != "true")
            return 100;
        vm.kind = 2;
        vm.translate();
        paint("volumes-restored");
        if (volumes.columnWidth(1) != 184 || dataCell(volumes.child(UI_VISUAL_TREE, 0), 1).text() != "local")
            return 101;
        // Drag the horizontal scrollbar, then resize a column at its shifted position.
        const auto volumeBounds = bounds("volumeGrid");
        const int thumbX = volumeBounds[0] + 40, thumbY = volumeBounds[3] - 6;
        sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), UI_POINTER_DOWN, thumbX, thumbY));
        sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), UI_POINTER_MOVE, thumbX + 180, thumbY));
        sunfleck::detail::check(ui_host_pointer(app.nativeHandle(), UI_POINTER_UP, thumbX + 180, thumbY));
        paint("volumes-scrolled");
        auto shifted = volumes.fromWindow(dataCell(volumes.child(UI_VISUAL_TREE, 0), 1).toWindow({})).x;
        if (shifted >= volumes.columnWidth(0))
            return 125;
        dragColumn(volumes, shifted, 24);
        if (volumes.columnWidth(0) != 244 || vm.config.contains("sort2"))
            return 126;
        vm.kind = 1;
        vm.cache[1] = parseRows(1, R"({"ID":"same","Repository":"demo","Tag":"red","CreatedAt":"2026-12-22 04:35:25 +0800 GMT+8"}
{"ID":"same","Repository":"demo","Tag":"blue"})");
        vm.display();
        paint("tags");
        auto imageGrid = vm.node("imageGrid");
        auto created = dataCell(imageGrid.child(UI_VISUAL_TREE, 0), 5);
        if (!singleLine(created) || created.text() != "2026-12-22 04:35:25 +0800 GMT+8" ||
            imageGrid.columnWidth(5) < 270)
            return 121;
        // Expanding the window gives the final column the extra space. A user resize overrides that default.
        const double initialTimeWidth = imageGrid.columnWidth(5);
        vm.clientWidth = 1440;
        resizeHost(2160, 1200, 144);
        vm.updateGridWidths();
        paint("images-dpi150");
        if (std::abs(imageGrid.columnWidth(5) - initialTimeWidth - 160) > 1)
            return 122;
        double timeEdge = 0;
        for (uint32_t i = 0; i < 6; ++i)
            timeEdge += imageGrid.columnWidth(i);
        dragColumn(imageGrid, timeEdge, -48);
        const auto manual = initialTimeWidth + 160 - 48;
        if (std::abs(vm.config.value("width1_5", 0.) - manual) > 1)
            return 123;
        vm.clientWidth = 1280;
        resizeHost(1280, 800, 96);
        vm.updateGridWidths();
        paint("image-width-restored");
        if (std::abs(imageGrid.columnWidth(5) - manual) > 1)
            return 124;
        vm.resourceTable().select("same|demo:red", false);
        vm.detail("overview");
        auto images = bounds("imageGrid");
        ui_host_pointer(app.nativeHandle(), UI_POINTER_MOVE, images[0] + 80, images[1] + 76);
        paint("image-detail");
        auto marker = [&](uint32_t i) {
            return pixelColor(vm.node(Desktop::gridIds[vm.kind]).child(UI_VISUAL_TREE, i).toWindow({2, 14}));
        };
        auto firstImage = vm.node("imageGrid").child(UI_VISUAL_TREE, 0);
        if (dataCell(firstImage, 0).toWindow({}).x < firstImage.toWindow({8, 0}).x ||
            marker(0) != 0x0f60aa || marker(1) != 0xe1effe)
            return 39;
        vm.resourceTable().select("same|demo:blue", true);
        vm.layout();
        paint("multi-select");
        if (marker(0) != 0x0f60aa || marker(1) != 0x0f60aa)
            return 40;
        vm.resourceTable().select("same|demo:red", false);
        vm.cache[1].erase(vm.cache[1].begin());
        vm.display();
        paint("remaining");
        if (vm.resourceTable().current() || vm.resourceTable().rows.size() != 1 || vm.resourceTable().rows.front().target != "demo:blue")
            return 7;
        vm.cache[1].clear();
        vm.display();
        paint("no-tags");
        if (vm.commands.canRemove() ||
            vm.node("inspect").propertyValue(UI_PROPERTY_IS_ENABLED).integer)
            throw std::runtime_error("Selection commands remained enabled with no resource");
        if (vm.resourceTable().source.itemCount())
            return 8;
        vm.kind = 0;
        vm.enterForm("run");
        paint("run");
        if (vm.node("targetInput").validation(UI_PROPERTY_TEXT).code != "model_error" ||
            !editText("targetInput", "-invalid") || vm.node("targetInput").validation(UI_PROPERTY_TEXT).status == UI_OK ||
            !editText("targetInput", "alpine") || vm.node("targetInput").validation(UI_PROPERTY_TEXT).status != UI_OK ||
            !editText("commandInput", "echo demo") ||
            !editText("environmentInput", "TEST=demo") || !vm.draft.value() ||
            vm.draft.value()->target != "alpine" || vm.draft.value()->command != "echo demo" ||
            vm.draft.value()->environment != "TEST=demo")
            return 118;
        vm.action("dismiss");
        if (vm.draft.value())
            return 119;
        vm.enterForm("run");
        page->poll(0);
        if (!vm.node("targetInput").text().empty() || !vm.node("environmentInput").text().empty() ||
            !editText("targetInput", "busybox") || vm.draft.value()->target != "busybox")
            return 120;
        vm.action("dismiss");
        auto settings = bounds("settings");
        ui_host_pointer(app.nativeHandle(), UI_POINTER_DOWN, settings[0] + 18, settings[1] + 18);
        ui_host_pointer(app.nativeHandle(), UI_POINTER_UP, settings[0] + 18, settings[1] + 18);
        paint("settings");
        if (vm.kind != 5 || vm.view.statusVersionsVisibility.value() != UI_COLLAPSED)
            return 5;
        const bool autoRefresh = vm.config.value("auto", true);
        pointerClick("auto");
        if (vm.config.value("auto", autoRefresh) == autoRefresh)
            return 133;
        pointerClick("auto");
        if (vm.config.value("auto", !autoRefresh) != autoRefresh)
            return 134;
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
        vm.node("language").setValue(vm.t("files") == "文件" ? 1 : 0);
        vm.action("language");
        if (vm.node("licenses").text() == previousLanguage || vm.node("licenses").text() != vm.t("licenses") ||
            vm.node("refresh").text() != Desktop::iconCaption(vm.t("refresh")) ||
            vm.node("cp_up").text() != vm.t("cp_up") || vm.node("logHint").text() != vm.t("logHint"))
            return 20;
        vm.config["theme"] = 1;
        vm.node("theme").setValue(2);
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
        vm.view.applicationLogSearch = "";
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
        vm.readingProjects = true;
        vm.projectLayout();
        page->poll(0);
        if (vm.node("primary").propertyValue(UI_PROPERTY_IS_ENABLED).integer)
            throw std::runtime_error("Import enabled while loading projects");
        vm.readingProjects = false;
        vm.projectLayout();
        page->poll(0);
        if (!vm.node("primary").propertyValue(UI_PROPERTY_IS_ENABLED).integer)
            throw std::runtime_error("Import disabled after loading projects");
        if (!checkHeader("projectGrid", "projectHead", "projectRule"))
            return 67;
        auto projectInfo = vm.node("projectInfo").text();
        if (vm.projectTable.rows.size() != 4 || vm.projectTable.rows.back().name != "metrics" ||
            std::get<ProjectRow>(vm.projectTable.rows.back().data).status != vm.t("profileDisabled") ||
            projectInfo.find(vm.t("profileDisabled")) == S::npos ||
            projectInfo.find("profiles   debug") == S::npos)
            return 88;
        auto checkProjectColors = [&](uint32_t barColor, uint32_t inactiveColor) {
            auto projectGrid = vm.node("projectGrid");
            auto selected = projectGrid.child(UI_VISUAL_TREE, 0);
            auto inactive = projectGrid.child(UI_VISUAL_TREE, 3);
            return pixelColor(selected.toWindow({3, 14})) == barColor &&
                   pixelColor(selected.toWindow({1, 14})) == barColor &&
                   pixelColor(inactive.toWindow({12, 4})) == inactiveColor;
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
        if (vm.projectTable.rows.size() != 4 || std::get<ProjectRow>(vm.projectTable.rows[0].data).services != "1 / 2")
            return 41;
        gridClick(grid[0] + 54, grid[1] + 42);
        paint("projects-folded");
        if (vm.node("projectGrid").childCount(UI_VISUAL_TREE) != 1)
            return 42;
        vm.projectSelect(demo.paths.front());
        vm.action("containers");
        // Row bindings must be correct on the first frame after a collection change.
        auto main = vm.node("containerGrid");
        auto rowColor = [&](uint32_t index) -> uint32_t {
            return pixelColor(main.child(UI_VISUAL_TREE, index).toWindow({12, 4}));
        };
        auto firstFrame = [&] {
            page->poll(0);
            return rowColor(0) == 0xffffff;
        };
        if (!firstFrame())
            return 70;
        paint("back-containers");
        if (vm.kind != 0 || vm.resourceTable().rows.size() != 2)
            return 43;
        auto groupId = main.child(UI_VISUAL_TREE, 0).debugId();
        auto groupItem = vm.resourceTable().source.item(0);
        auto serviceId = main.child(UI_VISUAL_TREE, 1).debugId();
        auto key = vm.cache[0].front().key;
        auto servicePoint = main.child(UI_VISUAL_TREE, 1).toWindow({50, 14});
        ui_host_pointer(app.nativeHandle(), UI_POINTER_MOVE, int(servicePoint.x), int(servicePoint.y));
        vm.post([&] {
            vm.stats[key] = {{"CPUPerc", "7.25%"}, {"MemUsage", "26 MiB"}};
            vm.display();
        });
        if (!firstFrame() || main.child(UI_VISUAL_TREE, 0).debugId() != groupId ||
            main.child(UI_VISUAL_TREE, 1).debugId() != serviceId || rowColor(1) != 0xe1effe)
            return 71;
        auto service = main.child(UI_VISUAL_TREE, 1);
        if (dataCell(service, 3).text() != "7.25%" || dataCell(service, 4).text() != "26 MiB")
            return 72;
        ui_host_pointer(app.nativeHandle(), UI_POINTER_MOVE, 0, 0);
        vm.resourceTable().select(key, false);
        auto reordered = vm.resourceTable().rows;
        std::swap(reordered[0], reordered[1]);
        reordered.insert(reordered.begin(), {"temporary", {}, {}, ContainerRow{"temporary"}});
        vm.resourceTable().update(std::move(reordered));
        // Growing the viewport can recycle the last visual. Its collection identity must survive.
        if (!firstFrame() || vm.resourceTable().source.item(2) != groupItem || rowColor(1) != 0xe0efff ||
            main.child(UI_VISUAL_TREE, 1).debugId() != serviceId || vm.resourceTable().focus != key)
            return 73;
        vm.display();
        if (!firstFrame() || vm.resourceTable().source.item(0) != groupItem || rowColor(1) != 0xe0efff ||
            main.child(UI_VISUAL_TREE, 1).debugId() != serviceId || vm.resourceTable().focus != key)
            return 74;
        vm.select(false, "group:web-stack", false, false, false);
        paint("containers-folded");
        if (main.childCount(UI_VISUAL_TREE) != 1 || vm.resourceTable().focus != key)
            return 44;
        vm.config["theme"] = 2;
        vm.translate();
        Rows many;
        for (int i = 0; i < 80; ++i)
            many.push_back({std::to_string(i), {}, {}, ContainerRow{std::to_string(i)}});
        vm.resourceTable().update(many);
        page->poll(0);
        if (rowColor(0) != 0x292b2e)
            return 75;
        auto origin = main.toWindow({50, 80});
        ui_host_scroll(app.nativeHandle(), int(origin.x), int(origin.y), 340);
        paint("scrolled");
        auto visible = main.child(UI_VISUAL_TREE, 2);
        auto visibleId = visible.debugId();
        auto visibleY = visible.toWindow({}).y;
        if (visible.text() == "2")
            return 76;
        // Name is the active sort key. Refresh a different field to keep the row in place.
        std::get<ContainerRow>(many.at(std::stoul(visible.text())).data).image = "updated";
        vm.resourceTable().update(std::move(many));
        page->poll(0);
        visible = main.child(UI_VISUAL_TREE, 2);
        if (visible.debugId() != visibleId || visible.toWindow({}).y != visibleY ||
            dataCell(visible, 1).text() != "updated")
            return 77;

        // Select recycled rows through the same hit test as a real click.
        for (uint32_t i : {2u, 3u})
        {
            auto row = main.child(UI_VISUAL_TREE, i);
            auto point = row.toWindow({50, 14});
            auto key = row.text();
            gridClick(int(point.x), int(point.y));
            paint("scrolled-selection-" + key);
            if (vm.resourceTable().focus != key || marker(i) != 0x90caff || (i == 3 && marker(2) == 0x90caff))
                return 97;
        }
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
    vm.fitClient(MulDiv(client.right, 96, GetDpiForWindow(vm.hwnd)), MulDiv(client.bottom, 96, GetDpiForWindow(vm.hwnd)));
    if (smoke && initial)
    {
        RECT actual{};
        if (!GetWindowRect(vm.hwnd, &actual) || !EqualRect(&actual, &*initial))
            return 30;
    }
    auto deadline = Clock::now() + 20s;
    while (page->poll(60) != UI_EXITED)
    {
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
                    if (vm.resourceTable().rows.empty())
                        return 13;
                    vm.action("settings");
                }
                else
                    return 0;
            }
        }
        vm.syncColumnDividers();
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
        code = run(test, S(args) == "--test-capture", S(args) == "--smoke", S(args) == "--test-input",
                   S(args) == "--test-startup", S(args) == "--test-gallery");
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
