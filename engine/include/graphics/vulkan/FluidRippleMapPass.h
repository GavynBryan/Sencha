#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/FullscreenPass.h>
#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/VulkanShaderCache.h>

struct FluidRippleMap;

// Draws a FluidRippleMap's rings into its texture, each over only the square it reaches. A frame
// with none draws nothing, and the texture is freed once it has gone unused a while.
class FluidRippleMapPass
{
public:
    // False leaves the pass inert: surfaces show no rings.
    [[nodiscard]] bool Setup(const RendererServices& services);
    void Teardown();

    // Outside any scope. Sets the map's TextureIndex once its texture holds the rings.
    void Record(const RenderFrame& frame, FluidRippleMap& map);

private:
    [[nodiscard]] bool EnsurePipeline();

    VulkanShaderCache* Shaders = nullptr;
    FullscreenPass Fullscreen;
    ShaderHandle Fragment;
    PipelineVariantSet<1, VkFormat> Pipeline;
    RenderTargetStore Store;
    RenderTargetId Image;
    QuietInterval Quiet;
};
