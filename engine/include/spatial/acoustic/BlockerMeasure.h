#pragma once

#include <ecs/EntityId.h>
#include <spatial/acoustic/AcousticLoss.h>
#include <spatial/acoustic/AcousticWay.h>

#include <span>

class PhysicsQueries;
class TriangleBvh;

// Metres past the wall, on either side of an opening, within which what stands there still covers it.
inline constexpr float kBlockerReach = 0.5f;
// The most an opening can lose, however little gets through what covers it.
inline constexpr float kMostBlocked = 120.0f;

struct StandingBlocker
{
    EntityId Entity;
    float Decibels = 0.0f;  // what it stops where it covers an opening completely
};

// What the blockers take from sound through the way's rectangle, from the part of the open air in it that each
// covers. Where two cover the same part the stronger counts. `walls` are the surfaces either side of it, and the
// blockers' bodies are found through `bodies`.
[[nodiscard]] AcousticLoss MeasureBlockers(const AcousticWay& way, std::span<const TriangleBvh* const> walls,
                                           std::span<const StandingBlocker> strongestFirst,
                                           const PhysicsQueries& bodies);
