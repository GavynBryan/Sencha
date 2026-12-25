#pragma once

#include <authored/AuthoredValue.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>

#include <cstdint>
#include <span>
#include <string_view>

struct GravityFrame;

// One time a cue happened, as the bindings presenting it read it.
struct CueOccurrence
{
    EntityId Actor{};
    EntityId Target{};
    Vec3d Point = Vec3d::Zero();
    Vec3d Normal = Vec3d::Zero();
    std::int64_t Seed = 0;
    std::int64_t Count = 1;
    // How hard, from 0 to 1.
    float Strength = 1.0f;
    // What the surface at Point is made of. With none, a presenter that has physics looks for it.
    GameplayTagId SurfaceKind{};
    // What presents it falls by this; null when it falls as Actor does.
    const ::GravityFrame* GravityFrame = nullptr;
};

// What a binding may read of an occurrence, as it names it with {"port": ...}.
struct CuePort
{
    std::string_view Name;
    AuthoredValue (*Read)(const CueOccurrence& occurrence);
};

[[nodiscard]] std::span<const CuePort> CuePorts();
// Null when no port has the name.
[[nodiscard]] const CuePort* FindCuePort(std::string_view name);
