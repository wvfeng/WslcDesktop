#pragma once

#include "ViewModels/Desktop.h"
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <map>

namespace command_style
{
inline constexpr double inset = 12.;

// Sunfleck's Auto width for a button has a 96 DIP floor. Measure captions in
// the same logical units as its DirectWrite renderer, including the glyph slot
// in Desktop::iconCaption. The button keeps its accessible name and states.
class CaptionWidths
{
    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format;
    std::map<S, double> cache;

  public:
    CaptionWidths()
    {
        if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                          reinterpret_cast<IUnknown **>(factory.GetAddressOf()))))
        {
            // Match the default TextFormat used by Sunfleck's compact controls.
            if (FAILED(factory->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                  DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.f, L"",
                                                  format.GetAddressOf())))
                format.Reset();
        }
    }

    double operator()(const S &caption)
    {
        if (auto it = cache.find(caption); it != cache.end())
            return it->second;

        const auto text = wide(caption);
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        DWRITE_TEXT_METRICS metrics{};
        double width = 14. * text.size();
        if (format && SUCCEEDED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                          format.Get(), 4096.f, 64.f, layout.GetAddressOf())) &&
            SUCCEEDED(layout->GetMetrics(&metrics)))
        {
            width = metrics.width;
        }
        return cache.emplace(caption, std::ceil(width)).first->second;
    }
};

// Only localized command strings, never resource names, enter this small cache.
inline double width(const S &caption)
{
    static thread_local CaptionWidths widths;
    return widths(caption) + 2 * inset;
}

inline void apply(Desktop &vm)
{
    for (const S id : {"primary", "start", "stop", "restart", "terminal", "tag", "inspect", "more", "refresh",
                       "open", "upload", "uploadDir", "download", "jobs", "cancel"})
    {
        // Start the icon at the same inset as the centered label's first
        // advance. The remainder of the reserved advance is the icon gap.
        auto glyph = vm.node(id + "Glyph");
        glyph.setWidth(16);
        glyph.setMargin({inset, 0, 0, 0});
        if (id != "primary" && id != "start")
            vm.node(id + "Box").setWidth(width(Desktop::iconCaption(vm.t(id))));
    }

    auto size = [&](const S &id, std::initializer_list<const char *> labels = {}) {
        double desired = 56.;
        if (labels.size() == 0)
            desired = std::max(desired, width(vm.t(id)));
        for (auto key : labels)
            desired = std::max(desired, width(vm.t(key)));
        vm.node(id).setWidth(desired);
    };
    for (auto id : {"cp_up", "cp_start", "cp_stop", "cp_validate", "cp_copy", "logClear", "save",
                    "go", "copy", "retry", "cancelAll", "openDir", "clearTransfers", "closeTransfers"})
        size(id);
    size("cp_logs", {"cp_logs", "pause"});
    size("cp_more", {"more"});
    size("dismiss", {"cancel"});
    size("create", {"createOnly"});
    size("ok", {"createRun", "run", "create", "pull", "tag"});
    for (const S tab : {"overview", "logs", "files", "stats", "raw"})
        vm.node(tab + "Box").setWidth(width(vm.t(tab == "raw" ? "inspect" : tab)));
}

inline void resource(Desktop &vm)
{
    auto fit = [&](const char *id, const S &caption) {
        auto box = vm.node(id);
        const double desired = width(caption);
        if (box.width() != desired)
            box.setWidth(desired);
    };
    fit("primaryBox", vm.view.primaryCaption.value());
    fit("startBox", vm.view.startCaption.value());
}
} // namespace command_style
