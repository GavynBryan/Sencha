#include "map/ArrowLabels.h"

#include "map/ArrowRoute.h"
#include "text/WrapWords.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>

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
// Where else a stack is tried, as parts of its size from its usual place: slid over its arrows, or for a
// single one beside it. Words are narrower than the room counted for them, so that is less than half.
constexpr std::array kSlid{ Vec2d(0.0f, 0.25f), Vec2d(0.0f, -0.25f) };
constexpr std::array kBeside{ Vec2d(-0.4f, 0.0f), Vec2d(0.4f, 0.0f) };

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
        PlaceTogether(StackLabels(downwards, Laid));
    }

private:
    struct PlaceFound
    {
        std::optional<Rect2d> Clear;
        // Of earlier stacks too.
        bool IsFree = false;
        // Somewhere clear of boxes the arrows were too far from each other to share a stack.
        bool RanApart = false;
    };

    static bool IsToSplit(const PlaceFound& found) { return !found.Clear && found.RanApart; }

    // In the order they are stacked in.
    void PlaceTogether(const LabelStack& stack)
    {
        const PlaceFound found = FindPlace(stack);
        if (IsToSplit(found))
        {
            for (const LabelStack& part : Split(stack))
                PlaceTogether(part);
            return;
        }
        Put(stack, found.Clear.value_or(PlaceAt(stack, kUsualAlong)));
    }

    // Between arrows that are apart at their usual place, or into single labels if none are.
    std::vector<LabelStack> Split(const LabelStack& stack) const
    {
        const std::span<const std::size_t> arrows = stack.Arrows;
        const bool areApartThere = SpreadsApart(stack, kUsualAlong);
        std::vector<LabelStack> parts;
        std::size_t begin = 0;
        for (std::size_t i = 1; i <= arrows.size(); ++i)
        {
            if (i < arrows.size() && areApartThere && !AreApart(arrows[i - 1], arrows[i], arrows.front(), kUsualAlong))
                continue;
            parts.push_back(StackLabels(arrows.subspan(begin, i - begin), Laid));
            begin = i;
        }
        return parts;
    }

    void Put(const LabelStack& stack, const Rect2d& at)
    {
        Taken.push_back(at);
        float top = at.Min().Y;
        for (const std::size_t arrow : stack.Arrows)
        {
            Rect2d& label = Laid.Labels[arrow];
            label.Position = { at.Center().X - label.Width() * 0.5f, top };
            top += label.Height();
        }
    }

    // On its arrows where there is room, or else slid over them, or beside the only one.
    PlaceFound FindPlace(const LabelStack& stack) const
    {
        const PlaceFound usual = FindPlaceAlong(stack, {});
        if (usual.IsFree || IsToSplit(usual))
            return usual;
        for (const Vec2d& over : kSlid)
            if (const PlaceFound slid = FindPlaceAlong(stack, over); slid.IsFree)
                return slid;
        // Beside several it would seem to be about the outermost alone.
        if (stack.Arrows.size() == 1)
            for (const Vec2d& over : kBeside)
                if (const PlaceFound beside = FindPlaceAlong(stack, over); beside.IsFree)
                    return beside;
        return usual;
    }

    // The nearest to the usual one that is clear of boxes and earlier stacks, or else of boxes alone.
    PlaceFound FindPlaceAlong(const LabelStack& stack, const Vec2d& over) const
    {
        const Rect2d reach = ReachOf(stack);
        const std::vector<Rect2d> boxes = Within(reach, Laid.Boxes);
        const std::vector<Rect2d> taken = Within(reach, Taken);
        const float length = std::max(RouteLength(Laid.Arrows[stack.Arrows.front()]), kStep);
        const float step = std::max(kStep / length, 1.0f / kMostSteps);
        PlaceFound found;
        for (float away = 0.0f; away <= 1.0f - kUsualAlong; away += step)
            for (const float along : { kUsualAlong + away, std::max(kUsualAlong - away, 0.0f) })
            {
                const Rect2d at = PlaceAt(stack, along, over);
                if (OverlapsAny(boxes, at))
                    continue;
                if (SpreadsApart(stack, along))
                    found.RanApart = true;
                else if (!OverlapsAny(taken, at))
                    return { .Clear = at, .IsFree = true };
                else if (!found.Clear)
                    found.Clear = at;
            }
        return found;
    }

    bool SpreadsApart(const LabelStack& stack, float along) const
    {
        return std::ranges::adjacent_find(stack.Arrows, [&](std::size_t one, std::size_t next) {
                   return AreApart(one, next, stack.Arrows.front(), along);
               }) != stack.Arrows.end();
    }

    bool AreApart(std::size_t one, std::size_t other, std::size_t first, float along) const
    {
        return DistanceToRoute(Laid.Arrows[one], PointOn(other, first, along)) > kMostApart;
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

    Rect2d PlaceAt(const LabelStack& stack, float along, const Vec2d& over = {}) const
    {
        Vec2d middle;
        for (const std::size_t arrow : stack.Arrows)
            middle += PointOn(arrow, stack.Arrows.front(), along) * (1.0f / static_cast<float>(stack.Arrows.size()));
        // Over its own box there is room only upwards.
        if (const MapArrow& any = Map.Arrows[stack.Arrows.front()]; any.From == any.To)
            middle.Y -= (stack.Size.Y - Metrics::kNote) * 0.5f;
        middle += Vec2d{ over.X * stack.Size.X, over.Y * stack.Size.Y };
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
