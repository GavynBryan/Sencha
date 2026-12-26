#pragma once

#include <math/geometry/2d/Rect2d.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// How a part of a map stands out.
enum class MapTone : std::uint8_t
{
    Plain,
    Quiet,
    Live,
    Warned,
    Failed,
};

struct MapNote
{
    std::string Text;
    MapTone Tone = MapTone::Plain;
};

// A place on a box's right side that an arrow can leave from.
struct MapOutlet
{
    std::string Key;
    std::string Label;
};

struct MapBox
{
    // What its owner calls it, the same from one map to the next.
    std::string Key;
    std::string Title;
    std::vector<MapNote> Notes = {};
    std::vector<MapOutlet> Outlets = {};
    // An arrow can be drawn from the box itself, beside those from its outlets.
    bool StartsArrows = false;
    // Its top left corner. One without is given a place by the arrows that lead to it.
    std::optional<Vec2d> At = {};
    float Width = 200.0f;
    MapTone Tone = MapTone::Plain;
    bool Selected = false;
};

struct MapArrow
{
    std::string Key;
    // Boxes, by their place in the map.
    std::size_t From = 0;
    std::optional<std::size_t> Outlet = {};
    std::size_t To = 0;
    std::string Label = {};
    MapTone Tone = MapTone::Plain;
    bool Selected = false;
};

// Labelled arrows between boxes, as whoever owns what they stand for wants them shown.
// docs/editor/boxes-and-arrows.md.
struct BoxMap
{
    std::vector<MapBox> Boxes;
    std::vector<MapArrow> Arrows;
};
