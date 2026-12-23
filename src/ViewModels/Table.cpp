#include "ViewModels/Table.h"
#include <algorithm>

void Table::update(Rows next)
{
    if (source.reconcile(next, &Row::key, &Row::data))
        std::erase_if(folded, [&](const S &key) { return std::ranges::find(next, key, &Row::key) == next.end(); });
    rows.swap(next);
}

void Table::select(S key, bool add)
{
    auto row = std::ranges::find(rows, key, &Row::key);
    if (row == rows.end())
        return;
    selection.select(size_t(row - rows.begin()), add);
    if (selection.containsKey(key))
        focus = std::move(key);
}

void Table::toggleBranch(sunfleck::Node grid, const S &key)
{
    auto it = std::ranges::find(rows, key, &Row::key);
    if (it == rows.end() || it + 1 == rows.end())
        return;
    const auto &child = (it + 1)->data;
    if (!(std::holds_alternative<ProjectRow>(child) && std::get<ProjectRow>(child).depth) &&
        !(std::holds_alternative<ContainerRow>(child) && std::get<ContainerRow>(child).depth))
        return;
    const bool expand = folded.contains(key);
    grid.setRowExpanded(source.item(uint32_t(it - rows.begin())).first, expand);
    if (expand)
        folded.erase(key);
    else
        folded.insert(key);
}

Row *Table::current()
{
    for (auto &r : rows)
        if (r.key == focus)
            return &r;
    return nullptr;
}
