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
    Mat4 ViewProjection;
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

// Draws a ParticleRenderFrame as quads facing the camera, along an axis or
// across one, four vertices per instance expanded in the vertex shader,
// sampling the bindless textures (set 1). Premultiplied output under (ONE, ONE_MINUS_SRC_ALPHA), so alpha and
// additive particles share one pipeline and one ordered stream; depth tested,
// never written. The instance stream is a partial scratch grant: what does not
// fit is dropped from the front of the stream, which is the farthest, and every
// dropped particle is added to the frame's health.
class ParticlePass
{
public:
    void Setup(const RendererServices& services);
    [[nodiscard]] ParticleDrawResult Draw(const FrameContext& frame, const Mat4& viewProjection,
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
