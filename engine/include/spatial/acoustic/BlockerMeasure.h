#pragma once

#include <ecs/EntityId.h>
#include <physics/PhysicsTypes.h>
#include <spatial/acoustic/AcousticLoss.h>
#include <spatial/acoustic/AcousticWay.h>

#include <bitset>
#include <cstddef>
#include <span>

class PhysicsQueries;

// Metres past the wall, on either side of an opening, within which what stands there still covers it.
inline constexpr float kBlockerReach = 0.5f;
// The most an opening can lose, however little gets through what covers it.
inline constexpr float kMostBlocked = 120.0f;

struct StandingBlocker
{
    EntityId Entity;
    PhysicsBodyId Body;
    float Decibels = 0.0f;  // what it stops where it covers an opening completely
    // Once measured: the open places of the rectangle where it is the strongest, and how far it is from the
    // middle of the wall along the way's normal, added up over them.
    std::size_t Covered = 0;
    float AlongSum = 0.0f;

    [[nodiscard]] float Along() const { return Covered > 0 ? AlongSum / static_cast<float>(Covered) : 0.0f; }
};

inline constexpr std::size_t kRaysAcross = 8;
inline constexpr std::size_t kRaysThrough = kRaysAcross * kRaysAcross;

// Which of the places the rays go through are open air. The rectangle can hold some of the wall.
[[nodiscard]] std::bitset<kRaysThrough> FindOpenPlaces(const AcousticWay& way, const AcousticZone& here,
                                                       const AcousticZone& there);

// What the blockers take from sound through the way's rectangle, from the part of its open places that each covers.
// Where two cover the same part the stronger counts. Adds to each one's Covered and AlongSum.
[[nodiscard]] AcousticLoss MeasureBlockers(const AcousticWay& way, const std::bitset<kRaysThrough>& open,
                                           std::span<StandingBlocker> strongestFirst,
                                           const PhysicsQueries& bodies);
