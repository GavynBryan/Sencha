#pragma once

#include "map/BoxMap.h"

#include <cstdint>
#include <string>
#include <vector>

enum class MapMarkKind : std::uint8_t
{
    Plate,
    Title,
    Text,
    // Text against the right side.
    Outlet,
    // Text in the middle, on a ground of its own.
    Label,
    Dot,
    Marquee,
};

// A rectangle of a map's picture, in window pixels, and what is written in it.
struct MapMark
{
    MapMarkKind Kind = MapMarkKind::Plate;
    Rect2d At{};
    std::string Text = {};
    MapTone Tone = MapTone::Plain;
    bool Selected = false;
    // Under the pointer.
    bool Hot = false;
};

struct MapLine
{
    std::vector<Vec2d> Points;
    MapTone Tone = MapTone::Plain;
    bool Lit = false;
    // The arrow head at its last point, as a share of a whole one's length. Zero for none.
    float Head = 0.0f;
};

// A map as it is drawn, whatever it is of: each list over the one before it, and in each the later over
// the earlier. MapSurface shows it.
struct MapDrawing
{
    // Nothing is drawn outside it.
    Rect2d Ground{};
    std::string Title = {};
    std::string Note = {};
    // How tall text is, in window pixels.
    float Font = 0.0f;
    std::vector<MapMark> Plates = {};
    std::vector<MapLine> Lines = {};
    std::vector<MapMark> Over = {};
};
