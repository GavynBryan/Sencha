#include "map/ArrowLabels.h"

#include "map/ArrowRoute.h"
#include "text/WrapWords.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

namespace
{
using Metrics = MapBoxMetrics;

constexpr float kMostWidth = 200.0f;
constexpr std::size_t kMostLines = 4;
// As map.rcss sizes a label.
constexpr float kLetterWidth = 0.91f * Metrics::kFont * kLowercaseWidth;

// Nearer the box an arrow leaves than the one it reaches, where several often meet.
constexpr float kUsualAlong = 0.4f;
// Between arrows whose labels are stacked: less than twice as far as arrows between the same boxes run.
constexpr float kMostApart = 30.0f;
// A place is looked for in steps this long, no longer than the room made around labels; or in longer
// ones on an arrow of more than this many.
constexpr float kStep = 2.0f * Metrics::kGrid;
constexpr float kMostSteps = 125.0f;

std::vector<Rect2d> Within(const Rect2d& area, std::span<const Rect2d> all)
{
    std::vector<Rect2d> within;
    std::ranges::copy_if(all, std::back_inserter(within), [&](const Rect2d& one) { return one.Overlaps(area); });
    return within;
}

class LabelPlacing
{
public:
    LabelPlacing(const BoxMap& map, LaidOutBoxMap& laid)
        : Map(map)
        , Laid(laid)
    {
    }

    void Place(const LabelStack& stack)
    {
        const std::size_t first = stack.Arrows.front();
        std::vector<std::size_t> downwards = stack.Arrows;
        std::ranges::stable_sort(downwards, {}, [&](std::size_t arrow) { return PointOn(arrow, first, kUsualAlong).Y; });
        // Arrows that run apart have no middle to share, so each run of near ones has a stack of its own.
        std::vector<std::size_t> near;
        for (const std::size_t arrow : downwards)
        {
            if (!near.empty() && AreApart(near.back(), arrow, first, kUsualAlong))
                PlaceNear(StackLabels(std::exchange(near, {}), Laid));
            near.push_back(arrow);
        }
        PlaceNear(StackLabels(near, Laid));
    }

private:
    // In the order they are stacked in.
    void PlaceNear(const LabelStack& stack)
    {
        const std::optional<Rect2d> clear = FindClearPlace(stack);
        if (!clear && stack.Arrows.size() > 1)
        {
            for (const std::size_t arrow : stack.Arrows)
                PlaceNear(StackLabels(std::span(&arrow, 1), Laid));
            return;
        }
        const Rect2d at = clear.value_or(PlaceAt(stack, kUsualAlong));
        Taken.push_back(at);
        float top = at.Min().Y;
        for (const std::size_t arrow : stack.Arrows)
        {
            Rect2d& label = Laid.Labels[arrow];
            label.Position = { at.Center().X - label.Width() * 0.5f, top };
            top += label.Height();
        }
    }

    // Of boxes, and if there is one such of the stacks before it.
    std::optional<Rect2d> FindClearPlace(const LabelStack& stack) const
    {
        const Rect2d reach = ReachOf(stack);
        const std::vector<Rect2d> boxes = Within(reach, Laid.Boxes);
        const std::vector<Rect2d> taken = Within(reach, Taken);
        const float length = std::max(RouteLength(Laid.Arrows[stack.Arrows.front()]), kStep);
        const float step = std::max(kStep / length, 1.0f / kMostSteps);
        std::optional<Rect2d> clearOfBoxes;
        for (float away = 0.0f; away <= 1.0f - kUsualAlong; away += step)
            for (const float along : { kUsualAlong + away, std::max(kUsualAlong - away, 0.0f) })
            {
                const Rect2d at = PlaceAt(stack, along);
                if (OverlapsAny(boxes, at) || SpreadsApart(stack, along))
                    continue;
                if (!OverlapsAny(taken, at))
                    return at;
                clearOfBoxes = clearOfBoxes.value_or(at);
            }
        return clearOfBoxes;
    }

    bool SpreadsApart(const LabelStack& stack, float along) const
    {
        return std::ranges::adjacent_find(stack.Arrows, [&](std::size_t one, std::size_t next) {
                   return AreApart(one, next, stack.Arrows.front(), along);
               }) != stack.Arrows.end();
    }

    bool AreApart(std::size_t one, std::size_t other, std::size_t first, float along) const
    {
        return (PointOn(one, first, along) - PointOn(other, first, along)).Magnitude() > kMostApart;
    }

    // Around everywhere it can be put.
    Rect2d ReachOf(const LabelStack& stack) const
    {
        Vec2d low = Laid.Arrows[stack.Arrows.front()].front();
        Vec2d high = low;
        for (const std::size_t arrow : stack.Arrows)
            for (const Vec2d& point : Laid.Arrows[arrow])
            {
                low = { std::min(low.X, point.X), std::min(low.Y, point.Y) };
                high = { std::max(high.X, point.X), std::max(high.Y, point.Y) };
            }
        return Rect2d::FromMinMax(low - stack.Size, high + stack.Size);
    }

    Rect2d PlaceAt(const LabelStack& stack, float along) const
    {
        Vec2d middle;
        for (const std::size_t arrow : stack.Arrows)
            middle += PointOn(arrow, stack.Arrows.front(), along) * (1.0f / static_cast<float>(stack.Arrows.size()));
        // Over its own box there is room only upwards.
        if (const MapArrow& any = Map.Arrows[stack.Arrows.front()]; any.From == any.To)
            middle.Y -= (stack.Size.Y - Metrics::kNote) * 0.5f;
        return Rect2d::FromCenterSize(middle, stack.Size);
    }

    // `along` runs the way `first` does, which joins the same boxes.
    Vec2d PointOn(std::size_t arrow, std::size_t first, float along) const
    {
        const bool runsBack = Map.Arrows[arrow].From != Map.Arrows[first].From;
        return PointAlongRoute(Laid.Arrows[arrow], runsBack ? 1.0f - along : along);
    }

    const BoxMap& Map;
    LaidOutBoxMap& Laid;
    std::vector<Rect2d> Taken;
};
} // namespace

std::vector<std::string> WrapMapLabel(std::string_view label)
{
    return WrapWords(label, kMostWidth / kLetterWidth, kMostLines);
}

Vec2d MapLabelSize(std::span<const std::string> lines)
{
    float width = 0.0f;
    for (const std::string& line : lines)
        width = std::max(width, LettersAcross(line) * kLetterWidth);
    return { width + 2.0f * Metrics::kPadding, static_cast<float>(lines.size()) * Metrics::kNote };
}

LabelStack StackLabels(std::span<const std::size_t> arrows, const LaidOutBoxMap& laid)
{
    LabelStack stack;
    std::ranges::copy_if(arrows, std::back_inserter(stack.Arrows),
                         [&](std::size_t arrow) { return !laid.LabelLines[arrow].empty(); });
    for (const std::size_t arrow : stack.Arrows)
        stack.Size = { std::max(stack.Size.X, laid.Labels[arrow].Width()), stack.Size.Y + laid.Labels[arrow].Height() };
    return stack;
}

void PlaceLabels(const BoxMap& map, std::span<const LabelStack> stacks, LaidOutBoxMap& laid)
{
    for (std::size_t i = 0; i < laid.Arrows.size(); ++i)
        laid.Labels[i].Position = PointAlongRoute(laid.Arrows[i], kUsualAlong) - laid.Labels[i].Size * 0.5f;
    LabelPlacing placing(map, laid);
    for (const LabelStack& stack : stacks)
        placing.Place(stack);
}
