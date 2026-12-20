#pragma once

#include <graphics/RenderFeature.h>
#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/FluidRippleMask.h>
#include <graphics/vulkan/FullscreenPass.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <render/FluidRippleClock.h>
#include <render/FluidRippleMap.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

// Moves the waves on fluids and draws a FluidRippleMap of them. It keeps their state in two images, each
// step drawn from one into the other. Still water, or water out of sight, draws nothing.
// Docs: docs/physics/fluid-volumes.md, "What it shows of what moves in it".
class FluidRippleMapPass
{
public:
    // False leaves the pass inert: surfaces show no waves.
    [[nodiscard]] bool Setup(const RendererServices& services);
    void Teardown();

    // Outside any scope. Sets the map's U, V and TextureIndex once its texture holds the waves.
    void Record(const RenderFrame& frame, FluidRippleMap& map);

private:
    struct Images
    {
        std::array<RenderTargetView, 2> State;
        RenderTargetView Map;
    };

    [[nodiscard]] bool BuildPipelines();
    void CreateImages(const RendererServices& services);
    [[nodiscard]] std::optional<Images> AcquireImages();
    // Frees the images, and forgets the waves in them, once there has been nothing to draw for a while.
    void Rest();

    void RunSteps(const FrameContext& frame, const FluidRippleMap& map, const FluidRippleClock::Owed& owed,
                  const Images& images, const FluidRippleMask::View& mask);
    // Inside the scope of `step`, which the impulses since `before` join.
    void DrawDips(VkCommandBuffer cmd, const FluidRippleMap& map, std::int64_t before, std::int64_t step) const;
    void DrawMap(const FrameContext& frame, const FluidRippleClock::Owed& owed, const Images& images,
                 const FluidRippleMask::View& mask) const;

    VulkanShaderCache* Shaders = nullptr;
    FluidRippleMask Mask;
    // The two differ in what they push: what a step and the map read of the state, and one dip.
    FullscreenPass FromState;
    FullscreenPass Dips;
    ShaderHandle StepFragment;
    ShaderHandle DipFragment;
    ShaderHandle MapFragment;
    VkPipeline StepPipeline = VK_NULL_HANDLE;
    VkPipeline DipPipeline = VK_NULL_HANDLE;
    VkPipeline MapPipeline = VK_NULL_HANDLE;

    RenderTargetStore Store;
    std::array<RenderTargetId, 2> StateImages;
    RenderTargetId MapImage;
    QuietInterval Quiet;

    FluidRippleClock Clock;
    // Which image holds the last step, and where that lies: the map's place moves on before it does.
    std::size_t Newest = 0;
    FluidRipplePlace StatePlace;
};
