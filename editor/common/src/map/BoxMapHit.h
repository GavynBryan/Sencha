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

struct MapReach
{
    // How near is near enough for the parts too thin to point at, in map units.
    float Near = 0.0f;
    // They are drawn, so they can be pointed at.
    bool Labels = true;
};

// What is at `point`, the parts drawn over the others first.
[[nodiscard]] MapHit HitBoxMap(const BoxMap& map, const LaidOutBoxMap& laid, Vec2d point, const MapReach& reach);
// The box at `point`, whatever else is there.
[[nodiscard]] std::optional<std::size_t> MapBoxAt(const LaidOutBoxMap& laid, Vec2d point);
