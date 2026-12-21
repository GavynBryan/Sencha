#pragma once

#include <core/logging/Logger.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <math/geometry/2d/Rect2d.h>
#include <render/extract/Camera.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// What one immediate-mode pipeline differs by: its shader pair, vertex
// attribute layout, topology, and whether it writes depth. Scratch upload,
// viewport and scissor, the view push constants, the format-keyed
// pipeline cache and the depth-off "on top" variant are shared below.
struct ImmediatePipelineConfig
{
    const std::uint32_t* VertexSpirv = nullptr;
    std::size_t          VertexWordCount = 0;
    const char*          VertexName = "";
    const std::uint32_t* FragmentSpirv = nullptr;
    std::size_t          FragmentWordCount = 0;
    const char*          FragmentName = "";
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

// Uploads a per-frame span of vertices to scratch and draws it into a region
// of the target under one view's push constants. A new vertex format is a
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
    [[nodiscard]] std::size_t MaxScratchVerticesPerSubmit() const;

private:
    [[nodiscard]] VkPipeline EnsurePipeline(const FrameContext& frame, bool onTop);
    // Empty `instances` binds the vertices alone.
    void Record(const FrameContext& frame, const Rect2d& region, const CameraRenderData& camera,
                std::span<const std::byte> vertices, std::span<const std::byte> instances,
                std::uint32_t drawVertices, std::uint32_t drawInstances, bool onTop);

    ImmediatePipelineConfig Config;
    std::uint32_t VertexStride = 0;
    VulkanBufferService* Buffers = nullptr;
    VulkanShaderCache* Shaders = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;
    GpuFrameScratch* Scratch = nullptr;
    Logger* Log = nullptr;
    bool LoggedOverflow = false;
    VkDevice Device = VK_NULL_HANDLE;
    ShaderHandle VertexShader;
    ShaderHandle FragmentShader;
    VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
    VkPipeline Pipeline = VK_NULL_HANDLE;       // depth-tested
    VkPipeline PipelineOnTop = VK_NULL_HANDLE;  // depth-test disabled
    VkFormat CachedColor = VK_FORMAT_UNDEFINED;
    VkFormat CachedDepth = VK_FORMAT_UNDEFINED;
    VkFormat CachedStencil = VK_FORMAT_UNDEFINED;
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

    [[nodiscard]] std::size_t MaxScratchVerticesPerSubmit() const { return Bytes.MaxScratchVerticesPerSubmit(); }

private:
    ImmediateBytePipeline Bytes;
};
