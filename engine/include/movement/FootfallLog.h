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
};

// One time a character's foot met the ground.
struct Footfall
{
    EntityId Entity{};
    FootfallCause Cause = FootfallCause::Step;
    // Metres per second: across the ground for a step, into it for a landing.
    float Speed = 0.0f;
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Up();
    GameplayTagId SurfaceKind{};
};

// The footfalls of the last tick simulated, as a World resource. FootfallSystem alone writes it, once
// a tick after every character has moved, so fixed logic reads the tick before.
struct FootfallLog
{
    std::vector<Footfall> Rows;
};
