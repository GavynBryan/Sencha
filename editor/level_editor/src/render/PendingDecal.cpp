#include "PendingDecal.h"

#include "document/DecalAuthoring.h"
#include "document/placement/PendingPlacement.h"

#include <assets/runtime/AssetSystem.h>

std::optional<DecalPlacement> PendingDecal::Of(const PendingPlacement* pending, const EditorDocument& document)
{
    if (pending == nullptr || !pending->Refusal.empty() || pending->Subject.Key != ComponentDefinition<Decal>::Identity)
        return std::nullopt;
    if (MaterialPath != pending->Subject.InHand)
    {
        MaterialPath = pending->Subject.InHand;
        Material = Assets.LoadLease(MaterialPath, AssetType::Material);
    }
    const EntityId none;
    const Decal decal =
        NewDecalAt(document, none, MaterialHandle::FromToken(Material.OpaqueToken()), pending->Placement);
    return DecalPlacedAt(document, none, decal, pending->Placement);
}
