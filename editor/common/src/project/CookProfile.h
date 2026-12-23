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
};

[[nodiscard]] std::span<const CookProfile> BuiltInCookProfiles();
[[nodiscard]] std::vector<CookProfile> ResolveCookProfiles(
    std::span<const CookProfile> projectProfiles);

[[nodiscard]] JsonValue WriteCookProfiles(std::span<const CookProfile> profiles);
[[nodiscard]] bool ReadCookProfiles(const JsonValue& value,
                                    std::vector<CookProfile>& out,
                                    std::string* error = nullptr);

