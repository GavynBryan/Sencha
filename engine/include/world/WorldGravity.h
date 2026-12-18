#pragma once

#include <math/Vec.h>

class World;

// How hard the world pulls, in metres per second squared: a World resource
// (docs/physics/rigid-bodies.md, "The world's gravity").
struct WorldGravity
{
    float Strength = 9.81f;
};

struct Gravity
{
    Vec3d Up = Vec3d::Up();
    float Strength = WorldGravity{}.Strength;

    // From zero, so an axis gravity does not act along is +0 rather than -0.
    [[nodiscard]] Vec3d Acceleration() const { return Vec3d::Zero() - Up * Strength; }
};

// A World with no WorldGravity answers with the default one.
[[nodiscard]] Gravity GravityOf(const World& world);
