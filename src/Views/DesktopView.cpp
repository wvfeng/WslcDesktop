#include "ViewModels/Desktop.h"
#include <sunfleck/components.hpp>
#include <sunfleck/fleck_page.hpp>

#include "main_page.hpp"

std::unique_ptr<sunfleck::FleckPage<Desktop>> loadDesktopView(App &app, Desktop &model)
{
    return sunfleck::generated::desktop::load(app, model);
}

sunfleck::Node Desktop::node(const S &id)
{
    if (auto cached = viewNodes.find(id); cached != viewNodes.end())
    {
        return cached->second;
    }
    auto remember = [&](sunfleck::Node node) {
        viewNodes.emplace(id, node);
        return node;
    };
    ui_node *found = nullptr;
    auto *handle = app.nativeHandle();
    if (ui_app_find_fleck_node(handle, id.c_str(), &found) == UI_OK)
    {
        return remember(app.findFleckNode(id.c_str()));
    }

    // Each grid is a nested UserControl with its own name scope.
    if (std::ranges::find(gridIds, id) != std::end(gridIds))
    {
        return remember(sunfleck::FrameworkElement(node(id + "View")).findNode(id.c_str()));
    }

    // Names inside a UserControl are local to its instance.
    for (const auto scope : {"navigationView", "resourcesView", "projectsView", "preferencesView",
                             "actionFormView", "statusView", "promptView"})
    {
        ui_node *host = nullptr;
        ui_component *component = nullptr;
        if (ui_app_find_fleck_node(handle, scope, &host) == UI_OK &&
            ui_node_get_component(host, &component) == UI_OK &&
            ui_component_find_node(component, id.c_str(), &found) == UI_OK)
        {
            return remember(sunfleck::FrameworkElement(component).findNode(id.c_str()));
        }
    }
    throw std::runtime_error("Unknown desktop view node: " + id);
}
