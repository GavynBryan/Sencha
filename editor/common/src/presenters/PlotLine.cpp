#include "presenters/PlotLine.h"

#include <algorithm>
#include <utility>

std::vector<Vec2d> PlotLine(std::span<const TimelineSample> samples, double start, double end)
{
    if (samples.empty() || end <= start)
        return {};
    const auto [least, most] = std::ranges::minmax(samples, {}, &TimelineSample::Value);
    const double low = std::min(0.0, least.Value);
    const double high = std::max(0.0, most.Value);
    const auto across = [&](const TimelineSample& sample) { return (sample.Time - start) / (end - start); };
    const auto place = [&](const TimelineSample& sample) {
        const double down = high > low ? (high - sample.Value) / (high - low) : 1.0;
        return Vec2d(static_cast<float>(across(sample)), static_cast<float>(down));
    };
    const auto column = [&](const TimelineSample& sample) {
        return std::min(kPlotColumns - 1, static_cast<std::size_t>(across(sample) * kPlotColumns));
    };

    const auto onClock = [&](const TimelineSample& sample) { return sample.Time >= start && sample.Time <= end; };
    std::vector<Vec2d> line;
    auto next = std::ranges::find_if(samples, onClock);
    const auto last = std::ranges::find_if_not(next, samples.end(), onClock);
    while (next != last)
    {
        const std::size_t here = column(*next);
        const auto stop = std::find_if(next, last, [&](const TimelineSample& sample) { return column(sample) != here; });
        auto [first, second] = std::ranges::minmax_element(next, stop, {}, &TimelineSample::Value);
        if (second < first)
            std::swap(first, second);
        line.push_back(place(*first));
        if (second != first)
            line.push_back(place(*second));
        next = stop;
    }
    // One value is held for a column: a point alone draws nothing.
    if (line.size() == 1)
    {
        const float width = 1.0f / static_cast<float>(kPlotColumns);
        line.front().X = std::min(line.front().X, 1.0f - width);
        line.push_back(line.front() + Vec2d(width, 0.0f));
    }
    return line;
}
