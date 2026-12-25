#pragma once

#include "map/BoxMapLayout.h"

#include <cstddef>
#include <cstdint>
#include <optional>

enum class MapPart : std::uint8_t
{
    Ground,
    Box,
    // Where an arrow is drawn from: an outlet, or the box itself.
    Outlet,
    Arrow,
    ArrowEnd,
};

struct MapHit
{
    MapPart Part = MapPart::Ground;
    // Of the box or the arrow.
    std::size_t Index = 0;
    // For an outlet; none for the box's own.
    std::optional<std::size_t> Outlet = {};

    friend bool operator==(const MapHit&, const MapHit&) = default;
};

// What is at `point`, or within `reach` of it for the parts too thin to point at. Map units.
[[nodiscard]] MapHit HitBoxMap(const BoxMap& map, const LaidOutBoxMap& laid, Vec2d point, float reach);
// The box at `point`, whatever else is there.
[[nodiscard]] std::optional<std::size_t> MapBoxAt(const LaidOutBoxMap& laid, Vec2d point);
