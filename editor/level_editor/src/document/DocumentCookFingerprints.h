#pragma once

#include "DocumentCookSnapshot.h"

#include <assets/cook/ProbeBake.h>
#include <assets/probes/ProbeVolumeFormat.h>
#include <assets/static_mesh/StaticMeshFormat.h>
#include <assets/texture/TextureFormat.h>
#include <navigation/NavigationFile.h>
#include <physics/CollisionFile.h>
#include <spatial/acoustic/AcousticZoneFile.h>
#include <world/scene/SmapFormat.h>

#include <cstdint>
#include <span>
#include <string_view>

class ComponentSerializerRegistry;

// One named identity per cook step plus the document publication identity.
// Constructed once, before cache resolution; execution reads these values and
// never recomputes a hash. Dependencies compose in resolved graph order, so a
// change to one input invalidates exactly the steps that depend on it.
struct DocumentCookFingerprints
{
    std::uint64_t Brush = 0;
    std::uint64_t Placements = 0;
    std::uint64_t LightmapSurfaces = 0;
    std::uint64_t Occlusion = 0;
    std::uint64_t Direct = 0;
    std::uint64_t Ao = 0;
    std::uint64_t Probe = 0;
    std::uint64_t Acoustics = 0; // zero when the snapshot has none to bake
    std::uint64_t Document = 0; // the cooked-cache key
};

// The version of each file format a cook publishes, this build's unless told
// otherwise. A build with another version refuses the file.
struct CookedFormatVersions
{
    std::uint32_t Scene = kSmapVersion;
    std::uint32_t Mesh = kSmeshFormatVersion;
    std::uint32_t Texture = kStexVersion;
    std::uint32_t Collision = kCollisionFormatVersion;
    std::uint32_t CollisionBackend = CollisionBackendVersion();
    std::uint32_t Probes = kProbeFormatVersion;
    std::uint32_t Navigation = kNavigationFormatVersion;
    std::uint32_t Acoustics = kAcousticFormatVersion;
};

// `reachableHalo` is the neighbor-zone occluder set within probe-ray reach, and
// `linkedHalos` the linked halos the bake follows, both resolved by the caller
// (the bake consumes the same sets). The document
// key folds the schema fingerprint `serializers` gives every component the cooked
// scene will hold, and `formats`, so a level restales with whatever would make a
// runtime refuse it.
[[nodiscard]] DocumentCookFingerprints ComputeDocumentCookFingerprints(
    const DocumentCookSnapshot& snapshot,
    const ComponentSerializerRegistry& serializers,
    double cellSize,
    std::span<const ProbeHaloZone* const> reachableHalo,
    std::span<const LinkedBakeHalo* const> linkedHalos = {},
    const CookedFormatVersions& formats = {});

// The named fingerprint for a cook step, so a receipt can pair a graph
// dependency edge with the input hash that gates its reuse. Steps without a
// named fingerprint (structure, collision, scene, publication) return 0.
[[nodiscard]] std::uint64_t DocumentCookStepFingerprint(
    const DocumentCookFingerprints& fingerprints, std::string_view stepId);
