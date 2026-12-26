#pragma once

#include "handles/ValueHandles.h"

#include <ecs/EntityId.h>
#include <physics/CollisionShape.h>

#include <vector>

class EditorScene;
struct Collider;
struct EditorComponentContext;

void WriteColliderShape(EditorScene& scene, EntityId entity, const CollisionShape& shape);

// A sphere's radius, a capsule's two ends and radius. A box has its faces instead.
[[nodiscard]] std::vector<ValueHandle> ColliderHandles(const EditorComponentContext& context, const Collider& collider);
