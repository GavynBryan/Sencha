#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <vector>

class PhysicsWorld;
class World;

// A sphere a strike reaches all of at once: a splash, a slam.
struct StrikeArea
{
    Vec3d Point = Vec3d::Zero();
    // Which way the surface it happened on faces; sight is tested from just off it.
    Vec3d Normal = Vec3d::Up();
    float Radius = 0.0f;
    // Never reached unless StrikesInstigator says so.
    EntityId Instigator{};
    bool StrikesInstigator = false;
    // Reaches only what a ray from the point meets first.
    bool NeedsSight = true;
    bool HitsCharacters = true;
};

// Every live entity with a pose whose body the area overlaps and, when it needs
// sight, that a ray from just off the point toward it meets before anything else,
// in identity order. Cleared before filling. Shot queries, triggers left out.
void FindStruckInArea(const PhysicsWorld& physics, const World& world, const StrikeArea& area,
                      std::vector<EntityId>& reached);
