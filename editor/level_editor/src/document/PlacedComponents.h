#pragma once

#include "EditorDocument.h"

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/registry/Registry.h>

// Visits each entity that has a T and stands somewhere: visit(entity, component, toWorld). By the scene's list of
// entities and not by component storage, whose order depends on how the level was edited.
template <typename T, typename VisitFn>
void ForEachPlacedComponent(const EditorDocument& document, const VisitFn& visit)
{
    const World& world = document.GetRegistry().Components;
    if (!world.IsRegistered<T>())
        return;
    for (const EntityId entity : document.GetScene().GetAllEntities())
    {
        const T* component = world.TryGet<T>(entity);
        const Transform3f* toWorld = document.GetScene().TryGetWorldTransform(entity);
        if (component != nullptr && toWorld != nullptr)
            visit(entity, *component, *toWorld);
    }
}
