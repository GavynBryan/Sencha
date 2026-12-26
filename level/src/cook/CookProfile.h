#pragma once

#include <core/json/JsonValue.h>

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace CookStepIds
{
    inline constexpr std::string_view RenderMeshes = "render_meshes";
    inline constexpr std::string_view Collision = "collision";
    inline constexpr std::string_view ReferencedAssets = "referenced_assets";
    inline constexpr std::string_view DirectLightmap = "direct_lightmap";
    inline constexpr std::string_view AmbientOcclusion = "ambient_occlusion";
    inline constexpr std::string_view IrradianceProbes = "irradiance_probes";
    inline constexpr std::string_view Navigation = "navigation";
    inline constexpr std::string_view Acoustics = "acoustics";
}

namespace CookOutputFamilies
{
    inline constexpr std::string_view Structure = "structure";
    inline constexpr std::string_view Collision = "collision";
    inline constexpr std::string_view ReferencedAssets = "referenced_assets";
    inline constexpr std::string_view DirectLightmap = "direct_lightmap";
    inline constexpr std::string_view AmbientOcclusion = "ambient_occlusion";
    inline constexpr std::string_view IrradianceProbes = "irradiance_probes";
    inline constexpr std::string_view Navigation = "navigation";
    inline constexpr std::string_view Acoustics = "acoustics";
}

enum class CookOutputDisposition
{
    Publish,
    Preserve,
    Withdraw,
};

struct CookOutputPolicy
{
    std::string Family;
    CookOutputDisposition Disposition = CookOutputDisposition::Preserve;
};

using CookLightColor = std::array<double, 3>; // linear red, green and blue
// Whether every channel is a finite number no lower than zero.
[[nodiscard]] bool IsCookLight(const CookLightColor& light);

// Compile-time cleanup of brush geometry, run on the cook's copy after cuts:
// the authored brushes are never changed. Every step is on unless a profile
// turns it off; with all three off a level cooks exactly as authored.
// (docs/plans/brush-subtract-and-cook-cleanup.md, section 7)
struct CookBrushCleanup
{
    bool RemoveHiddenFaces = true;   // faces buried in, or pressed flush against, opaque solids
    bool MergeRedundantFaces = true; // edges between coplanar faces of one brush that draw alike
    bool ResolveTJunctions = true;   // seam vertices shared, by bits, with the faces they touch

    [[nodiscard]] bool Any() const { return RemoveHiddenFaces || MergeRedundantFaces || ResolveTJunctions; }
    bool operator==(const CookBrushCleanup&) const = default;
};

// Each switch's project-file key and label, in one table so the file, the
// profile editor and the cook cannot name a switch differently.
struct CookBrushCleanupSwitch
{
    std::string_view Key;
    std::string_view Label;
    std::string_view Help;
    bool CookBrushCleanup::*Field;
};
inline constexpr std::array<CookBrushCleanupSwitch, 3> kCookBrushCleanupSwitches{ {
    { "removeHiddenFaces", "Remove hidden faces",
      "Drop faces buried inside, or pressed flush against, opaque solid brushes.",
      &CookBrushCleanup::RemoveHiddenFaces },
    { "mergeRedundantFaces", "Merge redundant faces",
      "Join neighbouring faces of one brush that lie in one plane and share a material and texture projection.",
      &CookBrushCleanup::MergeRedundantFaces },
    { "resolveTJunctions", "Resolve T-junctions",
      "Give every face the vertices other faces meet its edges at, so seams cannot open into cracks.",
      &CookBrushCleanup::ResolveTJunctions },
} };

// How finely a level is cut up and baked, and the light a bake assumes: it runs without the
// game, so it cannot read what the game is lit by. docs/editor/level-design.md, "Cook profiles".
struct CookBakeSettings
{
    double CellSize = 16.0;
    double LightmapTexelSize = 0.25;
    double LightmapMaxSize = 2048.0;
    double LightmapConeDegrees = 45.0;
    double OcclusionReach = 1.0;
    double OcclusionRays = 64.0;
    double ProbeReach = 100.0;
    double ProbeAlbedo = 0.35;
    double DiffuseWrap = 0.25;
    CookLightColor SkyLight{ 0.10, 0.12, 0.15 };
    CookLightColor GroundLight{ 0.04, 0.03, 0.02 };

    bool operator==(const CookBakeSettings&) const = default;
};

struct CookBakeNumber
{
    std::string_view Key;
    std::string_view Label;
    std::string_view Help;
    double Min;
    double Max;
    double Step;
    double CookBakeSettings::*Field;
};
inline constexpr std::array<CookBakeNumber, 9> kCookBakeNumbers{ {
    { "cellSize", "Cell size", "Brushes are gathered into one mesh for each cube of this many units.",
      1.0, 1024.0, 1.0, &CookBakeSettings::CellSize },
    { "lightmapTexelSize", "Lightmap texel size", "Units of surface one lightmap texel covers. Smaller is finer.",
      0.05, 4.0, 0.05, &CookBakeSettings::LightmapTexelSize },
    { "lightmapMaxSize", "Lightmap size limit",
      "The most texels a lightmap has along each side. A level that needs more is baked coarser.",
      128.0, 4096.0, 128.0, &CookBakeSettings::LightmapMaxSize },
    { "lightmapConeDegrees", "Lightmap chart angle",
      "Faces that turn more than this many degrees from each other are lit in separate charts.",
      5.0, 90.0, 1.0, &CookBakeSettings::LightmapConeDegrees },
    { "occlusionReach", "Ambient occlusion reach", "How many units away a surface still darkens another.",
      0.1, 8.0, 0.1, &CookBakeSettings::OcclusionReach },
    { "occlusionRays", "Ambient occlusion rays", "Rays traced for each lightmap texel. More is smoother and slower.",
      8.0, 512.0, 8.0, &CookBakeSettings::OcclusionRays },
    { "probeReach", "Probe reach", "A probe's ray that has met nothing after this many units has reached the sky.",
      1.0, 1000.0, 1.0, &CookBakeSettings::ProbeReach },
    { "probeAlbedo", "Bounce brightness", "How much of the light that reaches a surface bounces on into the probes.",
      0.0, 1.0, 0.05, &CookBakeSettings::ProbeAlbedo },
    { "diffuseWrap", "Diffuse wrap", "How far light wraps around a surface. Match the game's render.style.diffuse_wrap.",
      0.0, 1.0, 0.05, &CookBakeSettings::DiffuseWrap },
} };

struct CookBakeColor
{
    std::string_view Key;
    std::string_view Label;
    std::string_view Help;
    CookLightColor CookBakeSettings::*Field;
};
inline constexpr std::array<CookBakeColor, 2> kCookBakeColors{ {
    { "skyLight", "Sky light", "Light from above that probes gather. Match the game's render.ambient.sky.",
      &CookBakeSettings::SkyLight },
    { "groundLight", "Ground light", "Light from below that probes gather. Match the game's render.ambient.ground.",
      &CookBakeSettings::GroundLight },
} };

// A project-owned cook recipe. TargetSteps chooses work to refresh while
// OutputPolicies independently controls what the next published scene exposes.
// Stable string ids keep the project file forward-readable by editor versions
// that do not implement every step yet.
struct CookProfile
{
    std::string Id{};
    std::string Name{};
    std::vector<std::string> TargetSteps{};
    std::vector<CookOutputPolicy> OutputPolicies{};
    bool BuiltIn = false;
    CookBrushCleanup BrushCleanup{};
    CookBakeSettings Bake{};
    JsonValue AsRead{}; // from the project file, so a key this build does not know survives a save
};

// The built-in profile that runs every step.
inline constexpr std::string_view kFullCookProfileId = "full";

[[nodiscard]] std::span<const CookProfile> BuiltInCookProfiles();
[[nodiscard]] std::vector<CookProfile> ResolveCookProfiles(
    std::span<const CookProfile> projectProfiles);
// Whether `id` is a built-in profile or one of the project's.
[[nodiscard]] bool HasCookProfile(std::span<const CookProfile> projectProfiles, std::string_view id);

[[nodiscard]] JsonValue WriteCookProfiles(std::span<const CookProfile> profiles);
[[nodiscard]] bool ReadCookProfiles(const JsonValue& value,
                                    std::vector<CookProfile>& out,
                                    std::string* error = nullptr);
