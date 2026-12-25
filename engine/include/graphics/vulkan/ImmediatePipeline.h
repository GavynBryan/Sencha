#pragma once

#include <core/logging/Logger.h>
#include <core/logging/RepeatedFailureLog.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/ShaderPairPipeline.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <math/geometry/2d/Rect2d.h>
#include <render/extract/Camera.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

// What one immediate-mode pipeline differs by: its shader pair, vertex
// attribute layout, topology, and whether it writes depth. Scratch upload,
// viewport and scissor, the view push constants, the format-keyed
// pipeline cache and the depth-off "on top" variant are shared below.
struct ImmediatePipelineConfig
{
    // Names the shaders, the pipelines and the errors.
    const char*          Name = "";
    std::span<const std::uint32_t> VertexSpirv;
    std::span<const std::uint32_t> FragmentSpirv;
    std::vector<VertexInputAttributeDesc> Attributes;
    VkPrimitiveTopology  Topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkCullModeFlags      CullMode = VK_CULL_MODE_NONE;
    bool                 DepthWrite = false;
    // 0 = binding 0 is per-vertex data, one vertex drawn per element.
    // N > 0 = binding 0 is per-instance data; each submitted record draws N
    // vertices that the vertex shader derives from gl_VertexIndex (the
    // wide-line quad expansion), cutting upload size by the expansion factor.
    std::uint32_t        InstanceExpansion = 0;
    // > 0: binding 1 carries per-instance records of this stride (rate
    // INSTANCE); attributes with Binding == 1 index into it, and draws go
    // through SubmitInstanced with one record per instance. Exclusive with
    // InstanceExpansion, which already spends binding 0 on instance data.
    std::uint32_t        InstanceStride = 0;
    ColorBlendAttachmentDesc Blend{}; // default = opaque (no blend)
    // Sets specialization constant 0 when the target has no hardware sRGB write, for
    // a shader that declares kEncodeOutput and draws opaque straight to the display.
    bool                 EncodeForTarget = false;
    // GraphicsPipelineDesc's depth bias, for the depth-tested slot only (on-top draws ignore depth).
    float                DepthBiasConstantAwayFromEye = 0.0f;
    float                DepthBiasSlopeAwayFromEye = 0.0f;
};

// How many elements of binding 0 make something that can be drawn alone: all of `submitted` for a strip.
[[nodiscard]] std::uint32_t ElementsPerPrimitive(const ImmediatePipelineConfig& config, std::uint32_t submitted);

// Uploads a per-frame span of vertices to scratch and draws it into a region
// of the target under one view's push constants. Where scratch has no room for
// all of it, the whole primitives from its front that fit are drawn. A new vertex format is a
// config and shaders, never another copy of this plumbing. Hosts use the typed
// ImmediatePipeline below; this is its one implementation, over bytes.
class ImmediateBytePipeline
{
public:
    void Setup(const RendererServices& services, ImmediatePipelineConfig config, std::uint32_t vertexStride);
    void Teardown();

    void Submit(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                std::span<const std::byte> vertices, bool onTop);
    void SubmitInstanced(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                         std::span<const std::byte> vertices, std::span<const std::byte> instances,
                         std::uint32_t instanceCount, bool onTop);

    void SetCullMode(VkCullModeFlags mode);

private:
    // A prefix of one submitted stream, in this frame's scratch.
    struct Uploaded
    {
        VkBuffer Buffer = VK_NULL_HANDLE;
        VkDeviceSize Offset = 0;
        std::uint32_t Elements = 0;
    };

    [[nodiscard]] VkPipeline EnsurePipeline(const FrameContext& frame, bool onTop);
    // Empty `instances` binds the vertices alone.
    void Record(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                std::span<const std::byte> vertices, std::span<const std::byte> instances, bool onTop);
    // As many whole groups of `group` elements as there is room for.
    [[nodiscard]] Uploaded Upload(std::span<const std::byte> bytes, std::uint32_t stride, std::uint32_t group);
    void CloseFrameOfFailures(const FrameContext& frame);

    ImmediatePipelineConfig Config;
    std::uint32_t VertexStride = 0;
    VulkanBufferService* Buffers = nullptr;
    GpuFrameScratch* Scratch = nullptr;
    Logger* Log = nullptr;
    RepeatedFailureLog Overflows;
    std::uint64_t FrameOfOverflows = 0; // GpuFrameRetirement::Current
    ShaderPairPipeline ShaderPair;
    std::string DepthTestedName;
    std::string OnTopName;
    // Two sets, so a host that never draws on top never compiles for it.
    PipelineVariantSet<1, AttachmentFormatKey> DepthTested;
    PipelineVariantSet<1, AttachmentFormatKey> OnTop;
};

template <typename TVertex>
class ImmediatePipeline
{
public:
    void Setup(const RendererServices& services, ImmediatePipelineConfig config)
    {
        Bytes.Setup(services, std::move(config), sizeof(TVertex));
    }

    void Teardown() { Bytes.Teardown(); }

    // onTop = true draws without depth-testing (overlays visible through geometry);
    // false depth-tests against the scene. The camera is the view's, handed in
    // so a submission cannot disagree with the pass beside it.
    void Submit(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                std::span<const TVertex> vertices, bool onTop = false)
    {
        Bytes.Submit(frame, region, camera, std::as_bytes(vertices), onTop);
    }

    // `vertices` is drawn once per record in `instances`, Config.InstanceStride bytes each.
    void SubmitInstanced(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                         std::span<const TVertex> vertices, std::span<const std::byte> instances,
                         std::uint32_t instanceCount, bool onTop = false)
    {
        Bytes.SubmitInstanced(frame, region, camera, std::as_bytes(vertices), instances, instanceCount, onTop);
    }

    void SetCullMode(VkCullModeFlags mode) { Bytes.SetCullMode(mode); }

private:
    ImmediateBytePipeline Bytes;
};
