#pragma once

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

namespace JPH
{
class Body;
class ShapeFilter;
} // namespace JPH

// How two bodies are collided in a step: as the backend does, but for a pair that hides the seams between
// the faces of one body (docs/physics/rigid-bodies.md, "Crossing the level's seams").
void CollideWithoutSeams(const JPH::Body& first, const JPH::Body& second, JPH::Mat44Arg firstPlace,
                         JPH::Mat44Arg secondPlace, JPH::CollideShapeSettings& settings,
                         JPH::CollideShapeCollector& out, const JPH::ShapeFilter& filter);
