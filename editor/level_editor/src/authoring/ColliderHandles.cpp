#include "authoring/ColliderHandles.h"

#include "authoring/EntityValueTransaction.h"
#include "handles/CollisionShapeHandles.h"

#include <physics/components/Collider.h>

#include <memory>
#include <utility>

void WriteColliderShape(EditorScene& scene, EntityId entity, const CollisionShape& shape)
{
    if (Collider* collider = scene.GetRegistry().Components.TryGet<Collider>(entity))
        collider->Shape = shape;
}

std::vector<ValueHandle> ColliderHandles(const EditorComponentContext& context, const Collider& collider)
{
    if (collider.Shape.Type == CollisionShapeType::Box)
        return {};
    std::vector<ValueHandle> handles;
    for (PlacedShapeHandle& handle : CollisionShapeHandles(collider.Shape, context.Transform))
        handles.push_back({ .Key = "collider:" + handle.Key,
                            .Label = std::move(handle.Label),
                            .Shape = std::move(handle.Shape),
                            .BeginEdit = [context, before = collider.Shape, reshape = std::move(handle.Reshape)] {
                                return std::make_unique<EntityValueTransaction<float, CollisionShape>>(
                                    context, before, reshape, WriteColliderShape);
                            } });
    return handles;
}
