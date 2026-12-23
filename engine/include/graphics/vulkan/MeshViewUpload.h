#pragma once

#include <graphics/GpuFrameScratch.h>
#include <graphics/vulkan/Renderer.h>
#include <render/MeshViewUniforms.h>
#include <render/extract/Camera.h>

#include <optional>
#include <span>

// What the view's camera, its lights and the scene drawn so far say; the rest is the pass's own.
[[nodiscard]] MeshViewUniforms MeshViewUniformsOf(const FrameContext& frame, const CameraRenderData& camera,
                                                  const RenderLightSet& lights);

// The dynamic offset to bind the frame set at; none when the frame's scratch is full.
[[nodiscard]] std::optional<VkDeviceSize> UploadMeshViewUniforms(GpuFrameScratch& scratch, ScratchTag tag,
                                                                 const MeshViewUniforms& uniforms,
                                                                 std::span<const OpeningCut> cuts = {});
