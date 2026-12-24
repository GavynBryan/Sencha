#pragma once

#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanImageService.h>
#include <render/LightGpuTypes.h>

#include <cstdint>
#include <vulkan/vulkan.h>

class VulkanUploadContextService;

inline constexpr VkFormat kReflectionCubeFormat = kSceneColorFormat;

// The lighting descriptor set (set 2) every forward pipeline binds: the shadow maps, the probe
// volumes and the reflection cubes. Each binding always names an image, a cleared one until its own
// is made. docs/renderer/features-and-passes.md, "The lighting set".
class LightBindings
{
public:
    bool Setup(const RendererServices& services);
    bool CreateAtlas();
    bool CreateCubePool();
    // On the first frame that takes a picture: a game without reflection volumes holds none.
    bool CreateReflectionCubes();
    void Teardown();

    // Points volume slot `slot` at its three SH channel textures (R, G, B
    // coefficient volumes, resolved to their 3D views here), or back at the
    // dummy. Binding 2 is update-after-bind, so both are safe while frames
    // holding the set are in flight -- but only for a slot no in-flight
    // frame's UBO headers still name, since update-after-bind does not cover
    // an element a pending submission is dynamically using. ProbeVolumeSet is
    // what holds a vacated slot until the frames that named it retire; a
    // second caller would owe the same.
    void SetProbeVolume(std::uint32_t slot, ImageHandle r, ImageHandle g,
                        ImageHandle b);
    void ResetProbeVolume(std::uint32_t slot);

    [[nodiscard]] bool IsValid() const;
    [[nodiscard]] bool HasAtlas() const { return Atlas.IsValid(); }
    [[nodiscard]] bool HasCubePool() const { return CubePool.IsValid(); }
    [[nodiscard]] bool HasReflectionCubes() const { return ReflectionCubes.IsValid(); }
    [[nodiscard]] VkDescriptorSetLayout GetSetLayout() const { return SetLayout; }
    [[nodiscard]] VkDescriptorSet GetSet() const { return Set; }
    [[nodiscard]] VkImage GetAtlasImage() const;
    [[nodiscard]] VkImageView GetAtlasView() const;
    [[nodiscard]] VkImage GetCubePoolImage() const;
    // 2D render view of one cube face layer.
    [[nodiscard]] VkImageView GetCubeFaceView(std::uint32_t slot,
                                              std::uint32_t face) const;

    // Its layers are the slots' faces, kReflectionCubeFaces a slot, readable between frames.
    [[nodiscard]] VkImage GetReflectionCubesImage() const;

    void TransitionAtlasForWrite(VkCommandBuffer commandBuffer);
    void TransitionAtlasForRead(VkCommandBuffer commandBuffer);
    void TransitionCubePoolForWrite(VkCommandBuffer commandBuffer);
    void TransitionCubePoolForRead(VkCommandBuffer commandBuffer);

private:
    [[nodiscard]] bool CreateSamplers();
    [[nodiscard]] bool CreateDummies();
    [[nodiscard]] bool CreateSetObjects();
    void WriteBinding(std::uint32_t binding, std::uint32_t arrayElement, VkSampler sampler, ImageHandle image);
    void WriteSpotShadowMap(ImageHandle image);
    void WritePointShadowCubes(ImageHandle image);
    // An image its binding may name before anything is drawn into it: depth cleared to the far
    // plane, so what compares against it reads fully lit, and colour to black.
    [[nodiscard]] ImageHandle CreateCleared(const ImageCreateInfo& info);
    [[nodiscard]] bool ClearForSampling(ImageHandle image, const ImageCreateInfo& info);
    void DestroyCubeFaceViews();

    VulkanImageService* Images = nullptr;
    VulkanUploadContextService* Upload = nullptr;
    VkDevice Device = VK_NULL_HANDLE;

    ImageHandle Atlas;
    ImageHandle CubePool;          // kPointShadowFaceExtent D16 cube array
    ImageHandle ReflectionCubes;   // kReflectionCubeExtent RGBA16F cube array
    ImageHandle DummyShadowMap;    // 1x1 D16
    ImageHandle DummyShadowCube;   // 1x1, six-layer D16 cube array
    ImageHandle DummyProbeVolume;  // 1x1x1 RGBA16F 3D
    ImageHandle DummyReflectionCube;  // 1x1, six-layer RGBA16F cube array

    VkImageView CubeFaceViews[kMaxPointShadows * kPointShadowFaceCount] = {};

    VkSampler ShadowSampler = VK_NULL_HANDLE;       // comparison, border-clamped
    VkSampler PointShadowSampler = VK_NULL_HANDLE;  // comparison, edge-clamped
    VkSampler ProbeSampler = VK_NULL_HANDLE;        // linear
    VkSampler ReflectionSampler = VK_NULL_HANDLE;   // linear; the sampler cache's
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    VkSampler RawShadowSampler = VK_NULL_HANDLE;       // nearest depth
    VkSampler RawPointShadowSampler = VK_NULL_HANDLE;  // nearest cube depth
#endif
    VkDescriptorSetLayout SetLayout = VK_NULL_HANDLE;
    VkDescriptorPool Pool = VK_NULL_HANDLE;
    VkDescriptorSet Set = VK_NULL_HANDLE;
    VkImageLayout AtlasLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout CubeLayout = VK_IMAGE_LAYOUT_UNDEFINED;
};
