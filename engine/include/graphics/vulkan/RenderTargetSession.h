#pragma once

#include <graphics/RenderTargetId.h>
#include <graphics/vulkan/VulkanBarriers.h>
#include <vulkan/vulkan.h>

#include <cstdint>

// What last touched a colour plane. A target consumed within the frame has one
// image across every frame in flight, so its next write names these in the barrier
// that orders it after them. Docs: docs/renderer/resources.md.
struct RenderTargetAccess
{
    VkImageLayout Layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 Stage = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2 Access = VK_ACCESS_2_NONE;
};

// The two barriers a WithinFrame target lives by, and what they leave behind. Their
// correctness is an argument about submission order that no validation layer checks
// here, so it is stated in docs/renderer/resources.md and pinned by tests.
[[nodiscard]] constexpr VulkanBarriers::ImageTransition WithinFrameWriteBarrier(VkImage color,
                                                                                const RenderTargetAccess& last)
{
    VulkanBarriers::ImageTransition barrier{};
    barrier.Image = color;
    barrier.OldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.NewLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.SrcStage = last.Stage;
    barrier.DstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    barrier.SrcAccess = last.Access;
    barrier.DstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.AspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    return barrier;
}

// `readers` are the stages that sample it: RenderTargetDesc::Readers.
[[nodiscard]] constexpr VulkanBarriers::ImageTransition WithinFrameReadBarrier(VkImage color,
                                                                               VkPipelineStageFlags2 readers)
{
    VulkanBarriers::ImageTransition barrier{};
    barrier.Image = color;
    barrier.OldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.NewLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.SrcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    barrier.DstStage = readers;
    barrier.SrcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.DstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    barrier.AspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    return barrier;
}

[[nodiscard]] constexpr RenderTargetAccess AccessAfterWithinFrameRead(VkPipelineStageFlags2 readers)
{
    return { VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, readers, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT };
}

struct RenderTargetView;
class RenderTargetStore;

// Which of a target's planes a session brackets. ColourOnly leaves a depth plane
// that an earlier session this frame already holds as an attachment.
enum class RenderTargetPlanes : std::uint8_t
{
    ColourAndDepth,
    ColourOnly,
};

// Brackets recording into an offscreen target: its planes into attachment layouts,
// then the colour plane back to sampled, committing what touched it last to the
// store by id. Docs: docs/renderer/resources.md.
class RenderTargetSession
{
public:
    RenderTargetSession(VkCommandBuffer cmd, const RenderTargetView& target,
                        RenderTargetPlanes planes = RenderTargetPlanes::ColourAndDepth);
    ~RenderTargetSession() { End(); }

    RenderTargetSession(const RenderTargetSession&) = delete;
    RenderTargetSession& operator=(const RenderTargetSession&) = delete;
    RenderTargetSession(RenderTargetSession&&) = delete;
    RenderTargetSession& operator=(RenderTargetSession&&) = delete;

    // Idempotent; the destructor calls it.
    void End();

private:
    VkCommandBuffer Cmd = VK_NULL_HANDLE;
    VkImage Color = VK_NULL_HANDLE;
    RenderTargetStore* Store = nullptr;
    RenderTargetId Id;
    VkPipelineStageFlags2 Readers = VK_PIPELINE_STAGE_2_NONE;
    bool Ended = false;
};

// Copies what `source`'s open session has drawn so far into `copy`, a WithinFrame target of the same
// extent and format, for what is drawn after it to sample. Between two scopes over `source`, whose
// session stays open. Docs: docs/renderer/resources.md.
void CopyColor(VkCommandBuffer cmd, const RenderTargetView& source, const RenderTargetView& copy);
