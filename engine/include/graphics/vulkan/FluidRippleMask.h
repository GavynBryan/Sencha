#pragma once

#include <graphics/vulkan/MeshDrawSubmitter.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <render/FluidRippleMap.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class VulkanBufferService;
class VulkanPipelineCache;

// Where a FluidRippleMap has water: its surfaces, drawn from straight above. It lies a margin wider than
// the map all round, so it is drawn again only once the map has moved that far, or the surfaces have.
class FluidRippleMask
{
public:
    static constexpr int kMarginTexels = 64;
    static constexpr std::uint32_t kTexels = FluidRippleMap::kTexels + 2 * kMarginTexels;

    struct View
    {
        std::uint32_t TextureIndex = UINT32_MAX;
        // Texels from a place on the map to the same place on the mask.
        Vec2i ToMask = Vec2i(0, 0);
    };

    [[nodiscard]] bool Setup(const RendererServices& services);
    void Teardown();
    // Frees its image; the next Cover draws it again.
    void Evict();

    // Outside any scope. nullopt when its image could not be made.
    [[nodiscard]] std::optional<View> Cover(const FrameContext& frame, const FluidRipplePlace& map,
                                            std::span<const FluidRippleSurface> surfaces);

private:
    [[nodiscard]] bool BuildLayout();
    [[nodiscard]] VkPipeline BuildPipeline(VulkanPipelineCache& pipelines) const;
    [[nodiscard]] bool Covers(const FluidRipplePlace& map) const;
    void DrawSurfaces(const FrameContext& frame, const RenderTargetView& target);

    VulkanShaderCache* Shaders = nullptr;
    VulkanBufferService* Buffers = nullptr;
    VkDevice Device = VK_NULL_HANDLE;
    ShaderHandle Vertex;
    ShaderHandle Fragment;
    VkPipelineLayout Layout = VK_NULL_HANDLE;
    VkPipeline Pipeline = VK_NULL_HANDLE;
    MeshDrawSubmitter Submitter;
    RenderTargetStore Store;
    RenderTargetId Image;

    // What the image shows, while it holds any.
    FluidRipplePlace MaskPlace;
    std::vector<FluidRippleSurface> Drawn;
};
