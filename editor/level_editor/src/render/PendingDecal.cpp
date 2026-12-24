#include "PendingDecal.h"

#include "document/DecalAuthoring.h"
#include "document/placement/PendingPlacement.h"

#include <assets/runtime/AssetSystem.h>

void PendingDecal::AddTo(std::vector<DecalPlacement>& shown, const PendingPlacement* pending,
                         const EditorDocument& document)
{
    if (pending == nullptr || !pending->Refusal.empty() || pending->Subject.Key != ComponentDefinition<Decal>::Identity)
        return;
    if (MaterialPath != pending->Subject.InHand)
    {
        MaterialPath = pending->Subject.InHand;
        Material = Assets.LoadLease(MaterialPath, AssetType::Material);
    }
    const EntityId none;
    const Decal decal =
        NewDecalAt(document, none, MaterialHandle::FromToken(Material.OpaqueToken()), pending->Placement);
    shown.push_back(DecalPlacedAt(document, none, decal, pending->Placement));
}
