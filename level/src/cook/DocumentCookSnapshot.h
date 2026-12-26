#pragma once

#include "AcousticCookInput.h"
#include "BrushCookInput.h"
#include "DecalCookInput.h"
#include "FluidSurfaceCook.h"

#include <assets/cook/CookDiagnostic.h>
#include <assets/cook/DirectLightBake.h>
#include <assets/cook/LightingCookParams.h>
#include <assets/cook/LinkedLightTransport.h>
#include <assets/cook/NavigationCook.h>
#include <assets/cook/NavigationSettings.h>
#include <assets/cook/ProbeBake.h>
#include <assets/cook/StaticCollisionGeometry.h>
#include <core/assets/AssetId.h>
#include <core/json/JsonValue.h>
#include <ecs/EntityId.h>
#include <math/Mat.h>
#include <math/spatial/GridTransform3d.h>
#include <render/PresentationSettings.h>
#include <assets/static_mesh/MeshGeometry.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

struct ProbeVolumeInput
{
    GridTransform3d Grid;
    std::int32_t Priority = 0;
};

struct LightmapPlacement
{
    EntityId Entity;
    std::uint32_t SceneEntityIndex = UINT32_MAX;
    Mat4 ToWorld = Mat4::Identity();
    std::shared_ptr<const MeshGeometry> Geometry;
    Vec2d WorldExtent;
    std::uint32_t Chart = 0;
    // Bit per section; zero for a mesh authored not to block baked light.
    std::uint32_t OccludingSections = 0xFFFFFFFFu;
};

struct FluidSurfaceCookInput
{
    std::uint32_t SceneEntityIndex = UINT32_MAX;
    FluidSurface Surface;
};

// The components of the passthrough entity a SceneEntityIndex names, or null.
[[nodiscard]] inline JsonValue* SceneEntityComponents(JsonValue& scene, std::uint32_t sceneEntityIndex)
{
    JsonValue* entities = scene.Find("entities");
    if (entities == nullptr || !entities->IsArray() || sceneEntityIndex >= entities->Size())
        return nullptr;
    JsonValue* components = entities->AsArray()[sceneEntityIndex].Find("components");
    return components != nullptr && components->IsObject() ? components : nullptr;
}

// The captured document state one cook consumes: geometry, lights, probe
// volumes, halo occluders, resolved lighting parameters, and the passthrough
// scene. Collection gathers only what the resolved graph needs (a collision
// only cook leaves lights, charts, and placements empty); execution never
// infers step selection from a field being empty.
struct DocumentCookSnapshot
{
    JsonValue PassthroughScene;
    PresentationSettingsLayer Presentation;
    std::vector<std::string> ComposedFrom;
    AssetId SourceId; // as the document's file states it; none when it states none
    std::vector<std::filesystem::path> ContentRoots;
    LightingCookParams Lighting;
    CookBrushStreams Brushes;
    SurfaceByMaterialPath Surfaces; // of the materials of what collides
    std::set<std::string, std::less<>> BrushFaceDecalMaterialPaths;
    // Every product that asks what is solid reads these triangles: collision, navigation and acoustics.
    StaticCollisionGeometry Solid;
    // What did not go as authored (two brushes drawn over each other, a fluid's surface
    // cut coarser than it asked, a decal left out); warnings, reported with the cook.
    std::vector<CookDiagnostic> AuthoringDiagnostics;
    CookChartSet Charts;
    std::vector<LightmapPlacement> Placements;
    std::vector<FluidSurfaceCookInput> FluidSurfaces;
    DecalCookInput Decals;
    std::vector<BakeDirectLight> BakeLights;
    std::vector<BakeDirectLight> BounceLights;
    std::vector<ProbeVolumeInput> ProbeVolumes;
    std::vector<ProbeHaloZone> Halo; // without their Solids and Partings, which Acoustics has what it needs of
    std::vector<LinkedBakeHalo> LinkedHalos;

    // Navigation inputs, collected only when the navigation step runs. Settings
    // are absent when the project has no navigation.settings asset; the step
    // then publishes nothing.
    std::optional<NavigationSettings> Navigation;
    std::vector<NavLinkRecord> NavLinks;
    // What the zone's same-zone world links give its navigation; from the world cook.
    std::vector<NavLinkRecord> WorldLinkNavLinks;
    // Problems found while collecting (an invalid settings asset, more than
    // one); reported with the step's own diagnostics.
    std::vector<CookDiagnostic> NavigationDiagnostics;

    // Collected only when the acoustics step runs.
    std::optional<AcousticCookInput> Acoustics;
};

// A zone bakes a lightmap when it has Direct lights of its own or Direct light
// arrives through a link.
[[nodiscard]] inline bool BakesLightmap(const DocumentCookSnapshot& snapshot)
{
    return !snapshot.BakeLights.empty()
        || std::ranges::any_of(snapshot.LinkedHalos, [](const LinkedBakeHalo& halo)
                               { return !halo.DirectLights.empty(); });
}
