#include <graphics/vulkan/ReflectionCaptureRecorder.h>

#include <graphics/vulkan/SceneViewScope.h>
#include <graphics/vulkan/VulkanBarriers.h>
#include <render/LightGpuTypes.h>

#include <volk.h>

#include <cassert>
#include <optional>

namespace
{
constexpr VkExtent2D kFaceExtent{ kReflectionCubeExtent, kReflectionCubeExtent };

[[nodiscard]] constexpr VkImageSubresourceLayers FaceLayers(std::uint32_t first, std::uint32_t count)
{
    return { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = first, .layerCount = count };
}
} // namespace

void ReflectionCaptureRecorder::Setup(const RendererServices& services)
{
    Images = services.Images;
    SceneFormats = SceneScopeFormats(services);
    Targets.Setup(services);
}

bool ReflectionCaptureRecorder::CreateImages()
{
    RenderTargetDesc desc = MakeSceneViewTargetDesc(SceneFormats, "reflection_face");
    desc.Extent = kFaceExtent;
    desc.Transfers = VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    FaceTarget = Targets.Create(desc);
    WorkingCube = Images->Create(ImageCreateInfo{
        .Format = SceneFormats.TargetFormat,
        .Extent = kFaceExtent,
        .Usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .ViewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,
        .ArrayLayers = kReflectionCubeFaces,
        .DebugName = "Reflection working cube",
    });
    return Targets.Acquire(FaceTarget).has_value() && WorkingCube.IsValid();
}

void ReflectionCaptureRecorder::Teardown()
{
    Targets.Teardown();
    FaceTarget = {};
    if (WorkingCube.IsValid())
        Images->Destroy(WorkingCube);
    WorkingCube = {};
}

void ReflectionCaptureRecorder::RecordFace(const FrameContext& frame, std::uint32_t face,
                                           const std::function<void(const FrameContext&)>& draw)
{
    const std::optional<RenderTargetView> target = Targets.Acquire(FaceTarget);
    assert(target.has_value() && "CreateImages made it, and it is one image for every frame");
    RecordSceneView(frame, *target, SceneFormats, VkRect2D{ {}, kFaceExtent }, draw);
    MirrorIntoWorkingCube(frame.Cmd, *target, face);
}

void ReflectionCaptureRecorder::MirrorIntoWorkingCube(VkCommandBuffer cmd, const RenderTargetView& drawn,
                                                      std::uint32_t face)
{
    VulkanBarriers::TransitionImage(cmd, {
        .Image = drawn.ColorImage,
        .OldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .NewLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .SrcStage = drawn.Readers,
        .DstStage = VK_PIPELINE_STAGE_2_BLIT_BIT,
        .DstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
    });
    // What the last picture left of the face is not kept.
    VulkanBarriers::TransitionImage(cmd, {
        .Image = Images->GetImage(WorkingCube),
        .OldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .NewLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .SrcStage = VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_COPY_BIT,
        .DstStage = VK_PIPELINE_STAGE_2_BLIT_BIT,
        .SrcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .DstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .BaseArrayLayer = face,
    });

    constexpr std::int32_t kExtent = static_cast<std::int32_t>(kReflectionCubeExtent);
    const VkImageBlit mirrored{
        .srcSubresource = FaceLayers(0, 1),
        .srcOffsets = { { kExtent, 0, 0 }, { 0, kExtent, 1 } },
        .dstSubresource = FaceLayers(face, 1),
        .dstOffsets = { { 0, 0, 0 }, { kExtent, kExtent, 1 } },
    };
    vkCmdBlitImage(cmd, drawn.ColorImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, Images->GetImage(WorkingCube),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &mirrored, VK_FILTER_NEAREST);
    Targets.CommitColorAccess(FaceTarget, { VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_BLIT_BIT,
                                            VK_ACCESS_2_TRANSFER_READ_BIT });
}

void ReflectionCaptureRecorder::CopyCubeTo(VkCommandBuffer cmd, VkImage cubes, std::uint32_t firstLayer) const
{
    VulkanBarriers::TransitionImage(cmd, {
        .Image = Images->GetImage(WorkingCube),
        .OldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .NewLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .SrcStage = VK_PIPELINE_STAGE_2_BLIT_BIT,
        .DstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .SrcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .DstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
        .LayerCount = kReflectionCubeFaces,
    });
    VulkanBarriers::ImageTransition replaced{
        .Image = cubes,
        .OldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .NewLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .SrcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .DstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .DstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .BaseArrayLayer = firstLayer,
        .LayerCount = kReflectionCubeFaces,
    };
    VulkanBarriers::TransitionImage(cmd, replaced);

    const VkImageCopy wholeCube{
        .srcSubresource = FaceLayers(0, kReflectionCubeFaces),
        .srcOffset = {},
        .dstSubresource = FaceLayers(firstLayer, kReflectionCubeFaces),
        .dstOffset = {},
        .extent = { kReflectionCubeExtent, kReflectionCubeExtent, 1 },
    };
    vkCmdCopyImage(cmd, Images->GetImage(WorkingCube), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cubes,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &wholeCube);

    replaced.OldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    replaced.NewLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    replaced.SrcStage = VK_PIPELINE_STAGE_2_COPY_BIT;
    replaced.DstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    replaced.SrcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    replaced.DstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    VulkanBarriers::TransitionImage(cmd, replaced);
}
