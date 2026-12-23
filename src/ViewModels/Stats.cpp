#include "ViewModels/Desktop.h"
#include <format>

namespace
{
// Rasterize at twice the typical size so the same series can scale with the detail panel.
double drawSeries(sunfleck::Node image, const std::deque<double> &values, uint32_t color)
{
    constexpr int width = 1024, height = 180, pad = 9;
    std::vector<uint8_t> pixels(width * height * 4);
    auto paint = [&](int x, int y, double alpha) {
        auto *p = pixels.data() + 4 * (y * width + x);
        p[0] = uint8_t(color >> 16);
        p[1] = uint8_t(color >> 8);
        p[2] = uint8_t(color);
        p[3] = std::max(p[3], uint8_t(255 * std::clamp(alpha, 0., 1.)));
    };
    double peak = values.empty() ? 0 : std::ranges::max(values);
    auto level = [&](size_t i) {
        return height - pad - (height - 2 * pad) * (values[i] / std::max(.01, peak));
    };
    for (int x = 0; x < width; ++x)
    {
        for (int y = pad; y <= height - pad; y += (height - 2 * pad) / 3)
            paint(x, y, .18);
        if (values.empty())
            continue;
        const int last = width - pad;
        if (values.size() > 1 && x >= pad && x <= last)
        {
            double index = (x - pad) * double(values.size() - 1) / (last - pad);
            size_t i = std::min(size_t(index), values.size() - 2);
            double a = level(i), b = level(i + 1);
            double center = std::lerp(a, b, index - i);
            double slope = (b - a) * (values.size() - 1) / (last - pad);
            double half = 2.1 * std::hypot(1., slope);
            for (int y = std::max(0, int(center - half - 1)); y < height; ++y)
            {
                double fill = y > center ? .22 * (1. - double(y) / height) + .03 : 0.;
                paint(x, y, std::max(fill, half + .5 - std::abs(y - center)));
            }
        }
        if (x >= last - 8)
            for (int y = 0; y < height; ++y)
                paint(x, y, 7.5 - std::hypot(x - last, y - level(values.size() - 1)));
    }
    image.setImageRgba(pixels.data(), width, height);
    return peak;
}
} // namespace

void Desktop::renderStats()
{
    auto row = containers.current();
    bool running = row && row->running;
    bool available = running && stats.contains(containers.focus);
    view.statsContentVisibility = visibility(available);
    view.statsPlaceholderVisibility = visibility(!available);
    if (!available)
    {
        view.statsState = t(running ? "loading" : "statsStopped");
        return;
    }
    const auto &j = stats.at(containers.focus);
    output.clear();
    auto metric = [&](ViewState::Text &display, S label, S key) {
        S value = field(j, key);
        if (value.empty())
            value = "—";
        display = value;
        output += label + "   " + value + "\n";
    };
    metric(view.cpuValue, "CPU", "CPUPerc");
    metric(view.memValue, t("memory"), "MemPerc");
    metric(view.memUsage, t("memory"), "MemUsage");
    metric(view.netValue, t("netLabel"), "NetIO");
    metric(view.diskValue, t("diskLabel"), "BlockIO");
    metric(view.pidValue, t("pidLabel"), "PIDs");
    auto &cpu = history[containers.focus + "/CPUPerc"];
    double peak = drawSeries(node("cpuChart"), cpu, darkUI ? 0x79c1ff : 0x126fc4);
    drawSeries(node("memChart"), history[containers.focus + "/MemPerc"], darkUI ? 0x51d9c3 : 0x00897b);
    view.cpuPeak = t("peak") + std::format("  {:.2f}%", peak);
    view.statsHint = sampledAt + "    ·    " + std::to_string(cpu.size()) + " " + t("samples");
}
