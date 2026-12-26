#include "SelectionBounds.h"

#include "document/EditorScene.h"

std::optional<Aabb3d> SelectionWorldBounds(const EditorScene& scene, std::span<const SelectableRef> selection)
{
    Aabb3d bounds = Aabb3d::Empty();
    for (const SelectableRef& ref : selection)
    {
        if (!ref.Entity.IsValid())
            continue;
        if (const std::optional<Aabb3d> entityBounds = scene.EvaluatedWorldBounds(ref.Entity))
            bounds.ExpandToInclude(*entityBounds);
        else if (const Transform3f* transform = scene.TryGetWorldTransform(ref.Entity))
            bounds.ExpandToInclude(transform->Position);
    }
    return bounds.IsValid() ? std::optional<Aabb3d>(bounds) : std::nullopt;
}
