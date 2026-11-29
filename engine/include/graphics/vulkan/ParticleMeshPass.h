#pragma once

#include <graphics/vulkan/MeshDrawSubmitter.h>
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

// Mirrored by the push block in particle_mesh.vert.glsl and .frag.glsl.
struct ParticleMeshPushConstants
{
    Mat4 ViewProjection;
    // The forward path's ambient hemisphere: rgb, and the ambient floor in
    // the ground's w.
    Vec4 AmbientSky;
    Vec4 AmbientGround;
};

// What one Draw recorded.
struct ParticleMeshDrawResult
{
    std::uint32_t Drawn = 0;
    std::uint32_t DrawCalls = 0;
    std::uint64_t UploadBytes = 0;
};

// Draws a ParticleRenderFrame's mesh particles: each run one indexed instanced
// draw of its mesh through MeshDrawSubmitter, opaque, depth tested and written,
// lit by the ambient hemisphere alone. The instance stream is a partial scratch
// grant: what does not fit is dropped from the front, the farthest, and every
// mesh particle left undrawn is added to the frame's health.
class ParticleMeshPass
{
public:
    void Setup(const RendererServices& services);
    [[nodiscard]] ParticleMeshDrawResult Draw(const FrameContext& frame, const ParticleMeshPushConstants& push,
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
    MeshDrawSubmitter Submitter;
};
