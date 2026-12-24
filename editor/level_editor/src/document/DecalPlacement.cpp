#include "DecalPlacement.h"

#include "DecalComponent.h"
#include "EditorDocument.h"
#include "PlacedComponents.h"

#include <physics/components/CharacterController.h>
#include <physics/components/RigidBody.h>
#include <render/MaterialCache.h>
#include <render/StaticMeshComponent.h>
#include <world/registry/Registry.h>

namespace
{
    EntityId NearestAncestorWithMesh(const EditorDocument& document, EntityId entity)
    {
        const World& world = document.GetRegistry().Components;
        EntityId above = document.GetScene().GetParent(entity);
        while (above.IsValid() && world.TryGetIfRegistered<StaticMeshComponent>(above) == nullptr)
            above = document.GetScene().GetParent(above);
        return above;
    }
}

DecalPlacement DecalPlacedAt(const EditorDocument& document, EntityId entity, const Decal& decal,
                             const Transform3f& toWorld)
{
    return { .Entity = entity,
             .Material = decal.Material,
             .Box = DecalBoxOf(decal, toWorld),
             .Order = decal.Order,
             .OnlyOnMesh = NearestAncestorWithMesh(document, entity),
             .MovedByPhysics = IsMovedByPhysics(document, entity) };
}

std::vector<DecalPlacement> VisibleDecalsOf(const EditorDocument& document)
{
    std::vector<DecalPlacement> decals;
    ForEachPlacedComponent<Decal>(document, [&](EntityId entity, const Decal& decal, const Transform3f& toWorld) {
        if (document.GetScene().IsEntityEffectivelyVisible(entity))
            decals.push_back(DecalPlacedAt(document, entity, decal, toWorld));
    });
    return decals;
}

DecalFault FaultOf(const DecalPlacement& decal, std::optional<MaterialAlphaMode> material)
{
    if (!decal.Material.IsValid())
        return DecalFault::NoMaterial;
    if (!material.has_value())
        return DecalFault::MaterialUnreadable;
    if (*material != MaterialAlphaMode::Decal)
        return DecalFault::MaterialNotADecal;
    if (!(decal.Box.Size.X > 0.0f && decal.Box.Size.Y > 0.0f && decal.Box.Size.Z > 0.0f))
        return DecalFault::EmptyBox;
    if (decal.MovedByPhysics && !decal.OnlyOnMesh.IsValid())
        return DecalFault::MovesWithoutAMesh;
    return DecalFault::None;
}

DecalFault FaultInView(const DecalPlacement& decal, const MaterialCache& materials)
{
    const Material* material = materials.Get(decal.Material);
    return FaultOf(decal, material != nullptr ? std::optional(material->AlphaMode) : std::nullopt);
}

bool IsMovedByPhysics(const EditorDocument& document, EntityId entity)
{
    const World& world = document.GetRegistry().Components;
    for (; entity.IsValid(); entity = document.GetScene().GetParent(entity))
    {
        const RigidBody* body = world.TryGetIfRegistered<RigidBody>(entity);
        if ((body != nullptr && body->Motion != BodyMotion::Static)
            || world.TryGetIfRegistered<CharacterController>(entity) != nullptr)
            return true;
    }
    return false;
}
