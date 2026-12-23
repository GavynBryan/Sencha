#pragma once

#include <ecs/StoragePartitionId.h>
#include <math/Vec.h>
#include <world/ArrivalPoint.h>

#include <cstddef>
#include <optional>
#include <string_view>

class Logger;
class World;

// The gameplay tag that makes an arrival point a place where players begin.
inline constexpr std::string_view kPlayerStartTag = "arrival.start";

// Where a player goes when the level names no start: above the origin, so a
// body lands on a floor at zero instead of inside it.
inline constexpr Vec3d kDefaultPlayerStart{ 0.0f, 2.0f, 0.0f };

struct PlayerStarts
{
    // The start with the lowest persistent id, so every machine picks the same
    // one. Its place is turned only about world up: a start its designer tilted
    // still stands a player upright.
    std::optional<ArrivalPointPlace> First;
    std::size_t Count = 0;
};

// The arrival points tagged arrival.start, in `partition` when one is given.
[[nodiscard]] PlayerStarts FindPlayerStarts(const World& world,
                                            std::optional<StoragePartitionId> partition = std::nullopt);

// Where a player's body goes and which way it faces: the start, or the default
// facing the identity when the level names none. Either way it is said out loud
// when the level is not clear: no start and a start at the default look the
// same from outside.
[[nodiscard]] Transform3f PlayerStartPlace(const World& world, Logger& log);
