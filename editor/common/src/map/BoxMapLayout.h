#pragma once

#include "map/BoxMap.h"

#include <string>
#include <vector>

// The heights of a box's parts, in map units.
struct MapBoxMetrics
{
    static constexpr float kTitle = 26.0f;
    static constexpr float kNote = 16.0f;
    static constexpr float kOutlet = 18.0f;
    static constexpr float kPadding = 6.0f;
    // Text is this tall in a box drawn at one pixel for each unit.
    static constexpr float kFont = 11.0f;
    // A smaller scale than this makes a smudge of it, so none is drawn.
    static constexpr float kLeastTextScale = 5.0f / kFont;
    // An arrow's head is this long, or as long as the shortest straight end of an arrow where that is shorter.
    static constexpr float kHead = 10.0f;
    static constexpr float kShortestEnd = 14.0f;
    // A map is framed no smaller than this, which is still read at a glance.
    static constexpr float kLeastFramedScale = 9.0f / kFont;
    // Boxes are placed and moved in steps of this.
    static constexpr float kGrid = 10.0f;
};

// Where everything on a map is, in its units and in the map's order.
struct LaidOutBoxMap
{
    std::vector<Rect2d> Boxes;
    std::vector<std::vector<Vec2d>> Arrows;
    // Where an arrow's label is written, and the lines it is written on.
    std::vector<Rect2d> Labels;
    std::vector<std::vector<std::string>> LabelLines;

    // Around every box; empty at the origin when there is none.
    [[nodiscard]] Rect2d Bounds() const;
};

[[nodiscard]] LaidOutBoxMap LayOutBoxMap(const BoxMap& map);

// Where an arrow from `outlet` of `box` begins, or from the box itself without one.
[[nodiscard]] Vec2d MapOutletPoint(const MapBox& box, const Rect2d& at, std::optional<std::size_t> outlet);
