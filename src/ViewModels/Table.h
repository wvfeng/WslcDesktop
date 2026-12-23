#pragma once
#include "Models/Core.h"
#include <sunfleck/observable_collection.hpp>

using App = sunfleck::App;

struct Table
{
    Table() : watch(selection.subscribeCollectionChanged([this](const auto &) {
        if (!selection.containsKey(focus))
            focus = selection.empty() ? "" : selection.key(0);
    })) {}

    sunfleck::ObservableCollection<GridRow> source;
    sunfleck::SelectionCollection<GridRow> selection{source};
    Rows rows;
    std::set<S> folded;
    S focus;

    void update(Rows);
    void select(S key, bool add);
    void toggleBranch(sunfleck::Node grid, const S &key);
    Row *current();

  private:
    sunfleck::CollectionChangedConnection watch;
};
