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
    if (world.CountComponents<T>() == 0)
        return;
    for (const EntityId entity : document.GetScene().GetAllEntities())
    {
        const T* component = world.TryGet<T>(entity);
        if (component == nullptr)
            continue;
        if (const Transform3f* toWorld = document.GetScene().TryGetWorldTransform(entity))
            visit(entity, *component, *toWorld);
    }
}
