#pragma once

#include "handles/ValueHandles.h"

#include <ecs/EntityId.h>
#include <math/Quat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CollisionShape.h>

#include <vector>

class EditorScene;
struct Collider;
struct EditorComponentContext;

// A collider's shape where the runtime holds it: grown by its entity's scale,
// at the entity's place and turn.
struct PlacedCollisionShape
{
    CollisionShape Shape;
    Vec3d Centre;
    Quatf Turn;
};
[[nodiscard]] PlacedCollisionShape PlaceCollisionShape(const CollisionShape& authored, const Transform3f& entity);

// The two below take metres in the level and return the shape to author on an
// entity of this scale, none of whose axes is zero.
//
// A capsule keeps its height until the radius outgrows it.
[[nodiscard]] CollisionShape WithRadiusInLevel(CollisionShape authored, const Vec3d& scale, float radius);
// A capsule `height` tall whose end at `end` (1 its upper, -1 its lower) moved and whose other end did not.
[[nodiscard]] CollisionShape WithCapsuleEndMoved(CollisionShape authored, const Vec3d& scale, float end, float height);

void WriteColliderShape(EditorScene& scene, EntityId entity, const CollisionShape& shape);

// A sphere's radius, a capsule's two ends and radius. A box has its faces instead.
[[nodiscard]] std::vector<ValueHandle> ColliderHandles(const EditorComponentContext& context, const Collider& collider);
