#pragma once

#include <graphics/SceneReads.h>
#include <render/ShaderCatalog.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::size_t kMaterialShaderParamCount = 2;
// The one a sweep takes for a shader that ReadsSweep.
inline constexpr std::size_t kMeshSweepParam = 1;

struct MaterialShaderId
{
    std::uint32_t Value = 0;

    [[nodiscard]] bool IsValid() const { return Value != 0; }
    friend bool operator==(MaterialShaderId, MaterialShaderId) = default;
};

struct MaterialShaderDesc
{
    std::string_view Name;
    std::span<const std::uint32_t> FragmentSpirv;
    // What it samples of the scene behind a blended surface, through scene_behind.glsli.
    SceneReads Reads{};
    // A vertex stage that moves the mesh, written with mesh_vertex.glsli. Both or neither: the second
    // is the same source built with MESH_CLIP_DISTANCE, for a mesh drawn only on one side of a plane.
    std::span<const std::uint32_t> VertexSpirv{};
    std::span<const std::uint32_t> VertexClipDistanceSpirv{};
    // A second fragment stage for a blended surface, which draws what it mirrors beforehand, at half the size:
    // the first reads it by scene_reflection.glsli. It needs the scene's depth and colour in Reads.
    std::span<const std::uint32_t> MirroredFragmentSpirv{};
    // A second fragment stage for an opaque surface, whose colour is added to it: what it mirrors on screen, less the
    // room's picture that the first shows. Written with polished_surface.glsli.
    std::span<const std::uint32_t> PolishedFragmentSpirv{};
    // MeshSweep() has the sweep of the mesh, in place of the material's second row: docs/renderer/mesh-sweeps.md.
    bool ReadsSweep = false;
};

struct MaterialShaderType
{
    std::string Name;
    std::vector<std::uint32_t> FragmentSpirv;
    SceneReads Reads{};
    // Empty where the mesh's own vertex stage draws it.
    std::vector<std::uint32_t> VertexSpirv;
    std::vector<std::uint32_t> VertexClipDistanceSpirv;
    // Each empty where it has none.
    std::vector<std::uint32_t> MirroredFragmentSpirv;
    std::vector<std::uint32_t> PolishedFragmentSpirv;
    bool ReadsSweep = false;
};

// Docs: docs/renderer/material-shaders.md.
class MaterialShaderCatalog : public ShaderCatalog<MaterialShaderId, MaterialShaderType>
{
public:
    MaterialShaderCatalog();

    [[nodiscard]] MaterialShaderId Register(const MaterialShaderDesc& desc);

    // Unique per catalog, so a replaced catalog's ids are not mistaken for this one's.
    [[nodiscard]] std::uint64_t Stamp() const { return Stamp_; }

private:
    std::uint64_t Stamp_;
};
