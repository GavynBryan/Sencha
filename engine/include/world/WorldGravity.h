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

    // From zero, so an axis it does not point along is +0 rather than -0.
    [[nodiscard]] Vec3d Down() const { return Vec3d::Zero() - Up; }
    [[nodiscard]] Vec3d Acceleration() const { return Down() * Strength; }
};

// A World with no WorldGravity answers with the default one.
[[nodiscard]] Gravity WorldGravityOf(const World& world);
