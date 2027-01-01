#pragma once

#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>

#include <cstdint>
#include <vector>

enum class FootfallCause : std::uint8_t
{
    Step,
    Landing,
    Jump,
};

// One time a character's foot met the ground, or pushed off it.
struct Footfall
{
    EntityId Entity{};
    FootfallCause Cause = FootfallCause::Step;
    // Metres per second in the character's own time: across the ground for a step, into it for a landing, none for a
    // jump.
    float Speed = 0.0f;
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Up();
    GameplayTagId SurfaceKind{};
};

// The footfalls of one tick, as a World resource. FootfallSystem alone writes it, once every character has
// moved. Fixed logic runs before that, and so reads the previous tick's.
struct FootfallLog
{
    std::vector<Footfall> Rows;
};
