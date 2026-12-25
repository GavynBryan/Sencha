#pragma once

#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/ReflectionBlurPass.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanImageService.h>

#include <cstdint>
#include <functional>

// The backend half of the reflection pictures: draws the faces of one, in as many frames as it takes, into a
// working cube, and blurs the whole cube into its slot. docs/renderer/reflections.md, "The images".
class ReflectionCaptureRecorder
{
public:
    void Setup(const RendererServices& services);
    void Teardown();

    // What drawing needs, on the first frame that draws a face. `slots` holds the finished pictures, a cube each.
    [[nodiscard]] bool CreateImages(ImageHandle slots);

    // Draws a view of ReflectionFaceCamera into the working cube's `face`.
    void RecordFace(const FrameContext& frame, std::uint32_t face,
                    const std::function<void(const FrameContext&)>& draw);

    // Once all six are drawn. The slot is left readable.
    void BlurIntoSlot(VkCommandBuffer cmd, std::uint32_t slot);

private:
    void MirrorIntoWorkingCube(VkCommandBuffer cmd, const RenderTargetView& drawn, std::uint32_t face);

    VulkanImageService* Images = nullptr;
    FrameContext SceneFormats{};
    RenderTargetStore Targets;
    RenderTargetId FaceTarget;
    ImageHandle WorkingCube;
    ReflectionBlurPass Blur;
};
