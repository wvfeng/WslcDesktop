#include "ViewModels/Desktop.h"

namespace
{
constexpr uint32_t portsColumn = 5;
constexpr uint32_t imageTimeColumn = 5;
constexpr uint32_t createdColumn = 6;
constexpr uint32_t idColumn = 7;

void onGridChange(void *context, ui_node *, ui_grid_change change, uint32_t column, double width, uint32_t descending)
{
    auto &[owner, index] = *static_cast<Desktop::GridState *>(context);
    const S page = std::to_string(index);
    if (change == UI_GRID_SORT_CHANGED)
    {
        owner->config["sort" + page] = column;
        owner->config["desc" + page] = descending != 0;
    }
    else if (change == UI_GRID_COLUMN_WIDTH_CHANGED && !owner->updatingWidth)
    {
        owner->config["width" + page + "_" + std::to_string(column)] = width;
        if (index == 0 && column == portsColumn)
            owner->portColumnWidth = width;
        if (index == 1 && column == imageTimeColumn)
            owner->imageTimeWidth = width;
        else if (index == 1)
            owner->imageWidthDirty = true;
    }
}
}

void Desktop::initGrids()
{
    for (int i = 0; i < std::size(gridIds); ++i)
    {
        auto grid = node(gridIds[i]);
        const S page = std::to_string(i);
        double width{};
        for (uint32_t j = 0; ui_data_grid_column_width(grid.nativeHandle(), j, &width) == UI_OK; ++j)
        {
            const auto key = "width" + page + "_" + std::to_string(j);
            if (config.contains(key) && !(i == 0 && j == portsColumn) && !(i == 1 && j == imageTimeColumn))
                grid.setColumnWidth(j, std::clamp(config.value(key, width), 16., 4096.));
            if (config.value("sort" + page, -1) == int(j))
                grid.sortColumn(j, config.value("desc" + page, false));
        }
        gridStates[i] = {this, i};
        grid.onGridChanged(onGridChange, &gridStates[i]);
        grid.setPointerHandler(UI_POINTER_DOWN, UI_EVENT_PREVIEW,
            [](ui_node *sender, ui_node *source, ui_pointer_action, ui_event_phase, int32_t, int32_t, void *ctx) {
                auto &[owner, page] = *static_cast<GridState *>(ctx);
                if (owner->modal())
                    return 0;
                for (ui_node *item = source; item && item != sender;)
                {
                    uint64_t id = 0;
                    if (ui_node_get_item_identity(item, &id) == UI_OK && id)
                    {
                        uint32_t size = 0;
                        if (ui_node_get_text(item, nullptr, &size) != UI_OK || !size)
                            return 0;
                        S key(size, '\0');
                        if (ui_node_get_text(item, key.data(), &size) != UI_OK)
                            return 0;
                        key.resize(size - 1);
                        owner->activateRow(page, key, false);
                        return 1;
                    }
                    if (ui_node_get_parent(item, UI_VISUAL_TREE, &item) != UI_OK)
                        break;
                }
                return 0;
            }, &gridStates[i]);
    }
}

// Keep the original column indices for saved widths, sorting and model bindings.
bool Desktop::showColumn(uint32_t column) const
{
    const auto index = std::to_string(column);
    return config.value("show0_" + index,
                        config.contains("width0_" + index) || config.value("sort0", -1) == int(column));
}

void Desktop::toggleColumn(uint32_t column)
{
    config["show0_" + std::to_string(column)] = !showColumn(column);
    updateGridWidths();
}

void Desktop::updateGridWidths()
{
    if (kind != 0 && kind != 1)
        return;
    const bool imagesPage = kind == 1;
    const auto stretch = imagesPage ? imageTimeColumn : portsColumn;
    auto grid = node(gridIds[kind]);
    // Workspace border, table insets, vertical scrollbar and optional tree gutter.
    double remaining = clientWidth - navWidth() - 44 - (imagesPage ? 0 : 36);
    if (!imagesPage)
    {
        auto setWidth = [&](uint32_t column, double width) {
            if (grid.columnWidth(column) == width)
                return;
            updatingWidth = true;
            auto result = ui_data_grid_set_column_width(grid.nativeHandle(), column, width);
            updatingWidth = false;
            sunfleck::detail::check(result);
        };
        // Fit the six default columns down to the minimum window width. Never
        // replace a manually resized column, even if that requires scrolling.
        constexpr double regular[]{152, 144, 124, 74, 148};
        constexpr double compact[]{93, 91, 113, 62, 137};
        const double fraction = std::clamp((remaining - 716.) / 146., 0., 1.);
        for (uint32_t i = 0; i < portsColumn; ++i)
        {
            if (!config.contains("width0_" + std::to_string(i)))
                setWidth(i, std::floor(compact[i] + (regular[i] - compact[i]) * fraction));
        }
        for (const auto column : {createdColumn, idColumn})
        {
            const auto key = "width0_" + std::to_string(column);
            const double preferred = config.value(key, column == createdColumn ? 170. : 120.);
            const double width = showColumn(column) ? std::clamp(preferred, 16., 4096.) : 0.;
            setWidth(column, width);
        }
    }
    double columnWidth{};
    for (uint32_t i = 0; ui_data_grid_column_width(grid.nativeHandle(), i, &columnWidth) == UI_OK; ++i)
        if (i != stretch)
            remaining -= columnWidth;
    // Long port lists stay available in the overview without forcing every row
    // to scroll. An explicit user width takes precedence over the fitted width.
    const double minimum = imagesPage ? 270 : 220;
    const auto key = "width" + std::to_string(kind) + "_" + std::to_string(stretch);
    const double width = std::clamp(config.value(key, std::max(minimum, remaining)), 16., 4096.);
    if (imagesPage)
        imageWidthDirty = false;
    auto &current = imagesPage ? imageTimeWidth : portColumnWidth;
    if (width == current)
        return;
    ui_binding_value size{};
    size.kind = UI_VALUE_DOUBLE;
    size.number = width;
    updatingWidth = true;
    const auto status = ui_app_set_resource(app.nativeHandle(), imagesPage ? "ImageTimeWidth" : "PortWidth", &size);
    updatingWidth = false;
    sunfleck::detail::check(status);
    current = width;
}

namespace
{
const char *dividerHost(int page)
{
    return page == 4 ? "fileDividers" : page == 5 ? "projectDividers" : "mainDividers";
}

template<class F> bool forVisibleGrids(Desktop &desktop, F visit)
{
    if (!desktop.form.empty())
        return false;
    if (desktop.kind == 6)
        return visit(5);
    if (desktop.kind >= 4)
        return false;
    return (!desktop.maximized && visit(desktop.kind)) || (desktop.tab == "files" && visit(4));
}
}

// The SDK handles the drag and pointer capture. These non-interactive Borders
// follow its arranged columns, including the hierarchy gutter and horizontal scroll.
void Desktop::syncColumnDividers()
{
    if (imageWidthDirty && kind == 1)
        updateGridWidths();
    forVisibleGrids(*this, [this](int page) {
        auto grid = node(gridIds[page]);
        auto host = node(dividerHost(page));
        uint32_t used = 0;
        auto mark = [&](double edge) {
            if (edge < 1 || edge > clientWidth)
                return;
            if (used == host.childCount(UI_VISUAL_TREE))
            {
                auto line = app.createNode(UI_BORDER);
                line.setHorizontalAlignment("Left");
                line.setWidth(1);
                line.setResourceReference(UI_PROPERTY_BACKGROUND, "GridRule");
                host.append(line);
            }
            auto line = host.child(UI_VISUAL_TREE, used++);
            if (line.margin().left != edge - 1)
                line.setMargin({edge - 1, 0, 0, 0});
        };
        if (grid.childCount(UI_VISUAL_TREE))
        {
            auto row = grid.child(UI_VISUAL_TREE, 0);
            if (!row.childCount(UI_VISUAL_TREE))
                return false;
            auto layers = row.child(UI_VISUAL_TREE, 0);
            if (layers.childCount(UI_VISUAL_TREE) < 2)
                return false;
            // All row templates end with DataGridCellsPresenter and the selection bar.
            auto cells = layers.child(UI_VISUAL_TREE, layers.childCount(UI_VISUAL_TREE) - 2);
            auto count = cells.childCount(UI_VISUAL_TREE);
            double edge = grid.fromWindow(row.toWindow({})).x;
            for (uint32_t i = 1; i < count; ++i)
            {
                if (!grid.columnWidth(i))
                    continue;
                edge = grid.fromWindow(cells.child(UI_VISUAL_TREE, i).toWindow({})).x;
                mark(edge);
            }
            double next{};
            if (count && grid.columnWidth(count - 1) && ui_data_grid_column_width(grid.nativeHandle(), count, &next) != UI_OK)
                mark(edge + grid.columnWidth(count - 1));
        }
        else
        {
            double edge = 0, width{};
            for (uint32_t i = 0; ui_data_grid_column_width(grid.nativeHandle(), i, &width) == UI_OK; ++i)
                if (width)
                    mark(edge += width);
        }
        while (used < host.childCount(UI_VISUAL_TREE))
        {
            auto line = host.child(UI_VISUAL_TREE, used++);
            if (line.margin().left != clientWidth)
                line.setMargin({double(clientWidth), 0, 0, 0});
        }
        return false;
    });
}

bool Desktop::onColumnDivider(POINT point)
{
    if (modal())
        return false;
    const double scale = pixelScale();
    return forVisibleGrids(*this, [&](int page) {
        auto local = node(gridIds[page]).fromWindow({point.x / scale, point.y / scale});
        if (local.y < 0 || local.y >= 28 || local.x < 0)
            return false;
        auto host = node(dividerHost(page));
        for (uint32_t i = 0; i < host.childCount(UI_VISUAL_TREE); ++i)
            if (std::abs(host.child(UI_VISUAL_TREE, i).margin().left + 1 - local.x) <= 4)
                return true;
        return false;
    });
}

// Use the SDK's arranged rows. A display index can change on sort, scroll or
// expand, so pass only the row's stable business key to the deferred action.
bool Desktop::click(int x, int y, bool menu)
{
    if (modal() || (kind >= 4 && kind != 6) || !form.empty())
        return false;
    const double scale = pixelScale();
    const ui_point point{x / scale, y / scale};
    const bool project = kind == 6;
    const bool file = !project && tab == "files" && point.y >= node("fileGrid").toWindow({}).y;
    if (!project && !file && maximized)
        return false;

    const int page = project ? 5 : file ? 4 : kind;
    auto grid = node(gridIds[page]);
    auto local = grid.fromWindow(point);
    // Ordinary left clicks are routed by the grid. Intercept only the
    // hierarchy gutter and Windows context menus here.
    if (!menu && ((page != 0 && page != 5) || local.x >= 18))
        return false;
    auto footer = node(project ? "profileLabel" : file ? "fileInfo" : tab.empty() ? "statusCard" : "splitter").toWindow({});
    double right = file && previewOpen ? node("previewBox").toWindow({}).x : clientWidth - 10;
    if (local.x < 0 || local.y < 28 || point.x >= right || point.y >= footer.y)
        return false;

    for (uint32_t i = 0; i < grid.childCount(UI_VISUAL_TREE); ++i)
    {
        auto row = grid.child(UI_VISUAL_TREE, i);
        auto offset = row.fromWindow(point);
        if (offset.y < 0 || offset.y >= 28)
            continue;
        S key = row.text();
        if (!menu && !(project ? key.find('\n') == S::npos : key.starts_with("group:")))
            return false;
        activateRow(page, key, menu);
        return true;
    }
    return false;
}

void Desktop::activateRow(int page, const S &key, bool menu)
{
    const bool file = page == 4;
    if (page == 5)
    {
        post([this, key] {
            if (!modal() && kind == 6)
                projectSelect(key);
        });
        return;
    }
    const auto now = GetTickCount64();
    const bool twice = key == lastClickKey && page == lastClickPage &&
                       now - lastClickTime < GetDoubleClickTime() && !menu;
    lastClickKey = key;
    lastClickPage = page;
    lastClickTime = twice || menu ? 0 : now;
    // Synthetic pointer events carry no keyboard modifiers. Tests request multi-selection explicitly.
    const bool ctrl = !test && GetKeyState(VK_CONTROL) < 0;
    post([this, page, file, key, ctrl, twice, menu] {
        if (!modal() && (file ? tab == "files" : kind == page) &&
            std::ranges::find(tables[page]->rows, key, &Row::key) != tables[page]->rows.end())
            select(file, key, ctrl, twice, menu);
    });
}
