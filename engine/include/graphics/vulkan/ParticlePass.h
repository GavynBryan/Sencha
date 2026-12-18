#pragma once

#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <render/extract/ParticleExtraction.h>

#include <cstdint>

class GpuFrameScratch;
struct RenderFrameHealth;
class VulkanBufferService;
class VulkanDescriptorCache;

// Mirrored by the push block in particle_billboard.vert.glsl; offsets are
// asserted against it in the .cpp.
struct ParticlePushConstants
{
    Mat4 EyeRelativeViewProjection;
    Vec4 CameraRight;
    Vec4 CameraUp;
    Vec4 CameraPosition;
};

// What one Draw recorded.
struct ParticleDrawResult
{
    std::uint32_t Drawn = 0;
    std::uint32_t DrawCalls = 0;
    std::uint64_t UploadBytes = 0;
};

// Draws a ParticleRenderFrame's quads and ribbons in one premultiplied stream
// (docs/renderer/particles.md, "The pass", "Budget and scratch").
class ParticlePass
{
public:
    void Setup(const RendererServices& services);
    [[nodiscard]] ParticleDrawResult Draw(const FrameContext& frame, const CameraRenderData& camera,
                                          const ParticleRenderFrame& particles);
    void Teardown();

private:
    [[nodiscard]] bool EnsurePipeline(const FrameContext& frame);

    VulkanPipelineCache* Pipelines = nullptr;
    VulkanShaderCache* Shaders = nullptr;
    VulkanDescriptorCache* Descriptors = nullptr;
    VulkanBufferService* Buffers = nullptr;
    GpuFrameScratch* Scratch = nullptr;
    RenderFrameHealth* Health = nullptr;
    Logger* Log = nullptr;
    VkDevice Device = VK_NULL_HANDLE;

    ShaderHandle VertexShader;
    ShaderHandle FragmentShader;
    VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
    PipelineVariantSet<1, AttachmentFormatKey> Pipeline;
};
