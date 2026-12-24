#pragma once

#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/RenderTargetStore.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanImageService.h>

#include <cstdint>
#include <functional>

// The backend half of the reflection pictures: draws the faces of one, in as many frames as it takes, into a
// working cube, and copies the whole cube out. docs/renderer/reflections.md, "The images".
class ReflectionCaptureRecorder
{
public:
    void Setup(const RendererServices& services);
    void Teardown();

    // The images drawing needs, on the first frame that draws a face.
    [[nodiscard]] bool CreateImages();

    // Draws a view of ReflectionFaceCamera into the working cube's `face`.
    void RecordFace(const FrameContext& frame, std::uint32_t face,
                    const std::function<void(const FrameContext&)>& draw);

    // Once all six are drawn: into six layers of `cubes` from `firstLayer`, which are left readable.
    void CopyCubeTo(VkCommandBuffer cmd, VkImage cubes, std::uint32_t firstLayer) const;

private:
    void MirrorIntoWorkingCube(VkCommandBuffer cmd, const RenderTargetView& drawn, std::uint32_t face);

    VulkanImageService* Images = nullptr;
    FrameContext SceneFormats{};
    RenderTargetStore Targets;
    RenderTargetId FaceTarget;
    ImageHandle WorkingCube;
};
