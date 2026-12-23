#pragma once

#include <assets/probes/ProbeVolumeFormat.h>
#include <navigation/NavigationFile.h>
#include <spatial/acoustic/AcousticZoneFile.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

class AssetCatalog;
struct SmapSidecars;

// What a scene's sidecars hold, read and decoded and not yet part of any world.
struct StagedSidecars
{
    // For CollisionShapeCache::LoadBlob.
    std::optional<std::vector<std::byte>> CollisionShape;
    std::optional<ProbeVolumeFile> Probes;
    std::optional<NavigationFile> Navigation;
    std::optional<AcousticZoneFile> Acoustics;
    // One line for each sidecar the scene names that could not be used, with the reason.
    std::vector<std::string> Faults;
};

// Reads every sidecar the scene names. Any thread.
[[nodiscard]] StagedSidecars StageSidecars(const SmapSidecars& sidecars, const AssetCatalog& catalog);
