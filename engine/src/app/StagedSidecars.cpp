#include <app/StagedSidecars.h>

#include "DecodedAsset.h"

#include <physics/CollisionFile.h>
#include <world/scene/SmapFormat.h>

#include <utility>

StagedSidecars StageSidecars(const SmapSidecars& sidecars, const AssetCatalog& catalog)
{
    StagedSidecars staged;
    const auto stage = [&](const AssetRef& ref, auto decode, auto& into) {
        std::string fault;
        into = ReadDecodedAsset(ref, catalog, decode, fault);
        if (!into.has_value())
            staged.Faults.push_back(std::move(fault));
    };
    if (sidecars.Collision.has_value())
        stage(sidecars.Collision->Shape, DecodeCollisionFile, staged.CollisionShape);
    if (sidecars.Probes.has_value())
        stage(*sidecars.Probes, DecodeProbeVolumeFile, staged.Probes);
    if (sidecars.Navigation.has_value())
        stage(*sidecars.Navigation, DecodeNavigationFile, staged.Navigation);
    if (sidecars.Acoustics.has_value())
        stage(*sidecars.Acoustics, DecodeAcousticZoneFile, staged.Acoustics);
    return staged;
}
