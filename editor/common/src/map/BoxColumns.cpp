#include "map/BoxColumns.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
using Metrics = MapBoxMetrics;

constexpr float kBetweenRanks = 90.0f;
constexpr float kBetweenBoxes = 30.0f;
constexpr float kBetweenGroups = 60.0f;
// Around labels, and for the steps in which a place for them is looked for.
constexpr float kAroundLabels = 2.0f * Metrics::kPadding + Metrics::kGrid;

float UpToGrid(float length)
{
    return std::ceil(length / Metrics::kGrid) * Metrics::kGrid;
}

Vec2d SizeOf(const MapBox& box)
{
    const float rows = Metrics::kTitle + Metrics::kNote * static_cast<float>(box.Notes.size())
        + Metrics::kOutlet * static_cast<float>(box.Outlets.size());
    return { box.Width, UpToGrid(rows + Metrics::kPadding) };
}

// A box nothing before it leads to begins a group of its own, below the others.
class BoxColumns
{
public:
    explicit BoxColumns(const BoxMap& map)
        : Map(map)
        , Next(map.Boxes.size())
        , Spots(map.Boxes.size())
        , IsPlaced(map.Boxes.size(), false)
        , RoomOverBox(map.Boxes.size(), kBetweenBoxes)
    {
        for (const MapArrow& arrow : map.Arrows)
            Next[arrow.From].push_back(arrow.To);
        for (std::size_t first = 0; first < map.Boxes.size(); ++first)
            if (!IsPlaced[first])
                AddGroup(first);
    }

    // In the first gap its arrows cross on their way.
    void MakeRoomFor(const LabelStack& labels)
    {
        bool isMadeForStraight = false;
        for (const std::size_t index : labels.Arrows)
        {
            const MapArrow& arrow = Map.Arrows[index];
            if (arrow.Outlet && arrow.From != arrow.To)
                Widen(Columns[Spots[arrow.From].Column], labels.Size.X);
            else if (!std::exchange(isMadeForStraight, true))
                MakeRoomOnTheWay(arrow, labels);
        }
    }

    [[nodiscard]] std::vector<Rect2d> Place() const
    {
        std::vector<Rect2d> places(Map.Boxes.size());
        Vec2d corner;
        float bottom = 0.0f;
        for (std::size_t i = 0; i < Columns.size(); ++i)
        {
            const Column& column = Columns[i];
            if (i > 0 && column.Group != Columns[i - 1].Group)
                corner = { 0.0f, bottom + RoomOverGroup[column.Group] };
            float width = 0.0f;
            float y = corner.Y;
            for (const std::size_t box : column.Boxes)
            {
                y += box == column.Boxes.front() ? 0.0f : RoomOverBox[box];
                places[box] = Rect2d({ corner.X, y }, SizeOf(Map.Boxes[box]));
                y += places[box].Height();
                width = std::max(width, places[box].Width());
            }
            bottom = std::max(bottom, y);
            corner.X += UpToGrid(width) + column.RoomAfter;
        }
        return places;
    }

private:
    struct Spot
    {
        std::size_t Group = 0;
        std::size_t Column = 0;
        std::size_t Row = 0;
    };

    struct Column
    {
        std::size_t Group = 0;
        std::vector<std::size_t> Boxes;
        float RoomAfter = kBetweenRanks;
    };

    // One from an outlet runs out to the right wherever it leads.
    static void Widen(Column& column, float labels)
    {
        column.RoomAfter = std::max(column.RoomAfter, UpToGrid(labels + kAroundLabels));
    }

    void MakeRoomOnTheWay(const MapArrow& arrow, const LabelStack& labels)
    {
        const Spot& from = Spots[arrow.From];
        const Spot& to = Spots[arrow.To];
        if (from.Group == to.Group && from.Column != to.Column)
        {
            Widen(Columns[from.Column < to.Column ? from.Column : from.Column - 1], labels.Size.X);
            return;
        }
        const bool runsDown = from.Column == to.Column && from.Row < to.Row;
        const std::size_t row = runsDown ? from.Row + 1 : from.Row;
        float& room = row == 0 ? RoomOverGroup[from.Group] : RoomOverBox[Columns[from.Column].Boxes[row]];
        // A loop rises above its box, each further than the one before.
        const float loops = arrow.From == arrow.To ? static_cast<float>(labels.Arrows.size() + 1) * Metrics::kNote : 0.0f;
        room = std::max(room, UpToGrid(labels.Size.Y + loops + kAroundLabels));
    }

    void AddGroup(std::size_t first)
    {
        const std::size_t group = RoomOverGroup.size();
        RoomOverGroup.push_back(kBetweenGroups);
        IsPlaced[first] = true;
        for (std::vector<std::size_t> boxes = { first }; !boxes.empty();)
        {
            for (std::size_t row = 0; row < boxes.size(); ++row)
                Spots[boxes[row]] = { .Group = group, .Column = Columns.size(), .Row = row };
            std::vector<std::size_t> after = After(boxes);
            Columns.push_back({ .Group = group, .Boxes = std::move(boxes) });
            boxes = std::move(after);
        }
    }

    std::vector<std::size_t> After(const std::vector<std::size_t>& boxes)
    {
        std::vector<std::size_t> after;
        for (const std::size_t box : boxes)
            for (const std::size_t next : Next[box])
            {
                if (IsPlaced[next])
                    continue;
                IsPlaced[next] = true;
                after.push_back(next);
            }
        return after;
    }

    const BoxMap& Map;
    std::vector<std::vector<std::size_t>> Next;
    std::vector<Spot> Spots;
    std::vector<bool> IsPlaced;
    // Of every group, one group after another.
    std::vector<Column> Columns;
    std::vector<float> RoomOverBox;
    std::vector<float> RoomOverGroup;
};
} // namespace

std::vector<Rect2d> PlaceInColumns(const BoxMap& map, std::span<const LabelStack> labels)
{
    BoxColumns columns(map);
    for (const LabelStack& stack : labels)
        columns.MakeRoomFor(stack);
    return columns.Place();
}
