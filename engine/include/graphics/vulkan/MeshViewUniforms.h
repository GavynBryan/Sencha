#pragma once

#include <graphics/GpuFrameScratch.h>
#include <graphics/vulkan/Renderer.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <render/OpeningCut.h>
#include <render/RenderLight.h>
#include <render/extract/Camera.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>

struct GpuSpotShadow
{
    Mat4 ViewProjection;
    Vec4 AtlasScaleBias;
    Vec4 SamplingParams;
};

struct GpuPointShadow
{
    Vec4 PositionFar;
    Vec4 Params;
};

// What a view's lit draws read, uploaded once for each Draw of a pass that reads it. Mirrored by
// MeshView in mesh_view.glsli.
struct MeshViewUniforms
{
    Mat4 EyeRelativeViewProjection;
    Vec4 ViewPositionTime;
    Vec4 AmbientSky;
    Vec4 AmbientGround;
    std::array<float, 4> SceneDepthTerms{}; // DepthTermsOf the view's projection
    float DiffuseWrap = 0.0f;
    float MinAmbient = 0.0f;
    float ShadowDarkness = 1.0f;
    std::uint32_t BakedDirectEnabled = 1;
    std::uint32_t LightCount = 0;
    std::uint32_t LightImageCount = 0;
    // The copy of the opaque scene a blended surface may sample; UINT32_MAX where there is none.
    std::uint32_t SceneColorIndex = UINT32_MAX;
    std::uint32_t LightPad2 = 0;
    GpuLight Lights[kMaxForwardLights];
    std::uint32_t SpotShadowCount = 0;
    std::uint32_t BakedAoEnabled = 1;
    std::uint32_t ShadowPad1 = 0;
    std::uint32_t ShadowPad2 = 0;
    GpuSpotShadow SpotShadows[kMaxSpotShadows];
    std::uint32_t PointShadowCount = 0;
    std::uint32_t PointShadowPad0 = 0;
    std::uint32_t PointShadowPad1 = 0;
    std::uint32_t PointShadowPad2 = 0;
    GpuPointShadow PointShadows[kMaxPointShadows];
    std::uint32_t ProbeVolumeCount = 0;
    std::uint32_t ProbePad0 = 0;
    std::uint32_t ProbePad1 = 0;
    std::uint32_t ProbePad2 = 0;
    GpuProbeVolume ProbeVolumes[kMaxActiveProbeVolumes];
    std::uint32_t DebugView = 0;
    std::uint32_t OutlineStyleSlot = 0;
    // The scene's depth, while a blended surface may sample it; UINT32_MAX otherwise.
    std::uint32_t SceneDepthIndex = UINT32_MAX;
    // Of the FluidRippleMap the next two place; UINT32_MAX while there is none to sample.
    std::uint32_t FluidRippleIndex = UINT32_MAX;
    Vec4 FluidRippleU;
    Vec4 FluidRippleV;
    // These two last, so a view with none uploads nothing for them.
    GpuLightImage LightImages[kMaxLightImages];
    OpeningCut OpeningCuts[kMaxOpeningCuts];
};

// What the view's camera, its lights and the scene drawn so far say; the rest is the pass's own.
[[nodiscard]] MeshViewUniforms MeshViewUniformsOf(const FrameContext& frame, const CameraRenderData& camera,
                                                  const RenderLightSet& lights);

// The dynamic offset to bind the frame set at; none when the frame's scratch is full.
[[nodiscard]] std::optional<VkDeviceSize> UploadMeshViewUniforms(GpuFrameScratch& scratch, ScratchTag tag,
                                                                 const MeshViewUniforms& uniforms,
                                                                 std::span<const OpeningCut> cuts = {});
