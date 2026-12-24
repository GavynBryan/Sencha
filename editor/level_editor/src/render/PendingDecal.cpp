#include "PendingDecal.h"

#include "document/DecalAuthoring.h"
#include "document/placement/PendingPlacement.h"

#include <assets/runtime/AssetSystem.h>

void PendingDecal::AddTo(std::vector<DecalPlacement>& shown, const PendingPlacement* pending,
                         const EditorDocument& document)
{
    if (pending == nullptr || !pending->Refusal.empty() || pending->Subject.Key != ComponentDefinition<Decal>::Identity)
        return;
    if (MaterialPath != pending->Subject.HeldAssetPath)
    {
        MaterialPath = pending->Subject.HeldAssetPath;
        Material = Assets.LoadLease(MaterialPath, AssetType::Material);
    }
    const EntityId parent = DecalParentOn(document, pending->LandedOn);
    const Decal decal =
        NewDecalAt(document, parent, MaterialHandle::FromToken(Material.OpaqueToken()), pending->Placement, shown);
    shown.push_back(DecalPlacementUnder(document, parent, decal, pending->Placement));
}
