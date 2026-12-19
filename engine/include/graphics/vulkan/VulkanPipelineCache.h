#pragma once

#include <core/logging/LoggingProvider.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

class VulkanDeviceService;

//=============================================================================
// VulkanPipelineCache
//
// Caches VkPipeline objects by content-hashing a GraphicsPipelineDesc. The
// cache owns every pipeline it hands out; callers receive raw VkPipelines and
// must not destroy them. Lifetime is service-scoped.
//=============================================================================

struct VertexInputBindingDesc
{
    uint32_t Binding = 0;
    uint32_t Stride = 0;
    VkVertexInputRate InputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    bool operator==(const VertexInputBindingDesc&) const = default;
};

struct VertexInputAttributeDesc
{
    uint32_t Location = 0;
    uint32_t Binding = 0;
    VkFormat Format = VK_FORMAT_UNDEFINED;
    uint32_t Offset = 0;

    bool operator==(const VertexInputAttributeDesc&) const = default;
};

struct ShaderSpecializationConstant
{
    uint32_t Id = 0;
    uint32_t Value = 0;

    bool operator==(const ShaderSpecializationConstant&) const = default;
};

struct ColorBlendAttachmentDesc
{
    bool BlendEnable = false;
    VkBlendFactor SrcColor = VK_BLEND_FACTOR_ONE;
    VkBlendFactor DstColor = VK_BLEND_FACTOR_ZERO;
    VkBlendOp ColorOp = VK_BLEND_OP_ADD;
    VkBlendFactor SrcAlpha = VK_BLEND_FACTOR_ONE;
    VkBlendFactor DstAlpha = VK_BLEND_FACTOR_ZERO;
    VkBlendOp AlphaOp = VK_BLEND_OP_ADD;
    VkColorComponentFlags WriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    bool operator==(const ColorBlendAttachmentDesc&) const = default;
};

// Adds what is drawn to what the target holds.
[[nodiscard]] constexpr ColorBlendAttachmentDesc AdditiveBlend()
{
    return { .BlendEnable = true,
             .SrcColor = VK_BLEND_FACTOR_ONE, .DstColor = VK_BLEND_FACTOR_ONE,
             .SrcAlpha = VK_BLEND_FACTOR_ONE, .DstAlpha = VK_BLEND_FACTOR_ONE };
}

// Stencil state, for a pipeline that writes or tests a clip mask. Front and back
// share one description: nothing using this is culled, so a per-face split would
// be two names for the same value.
//
// The reference, compare mask and write mask stay dynamic -- they change per
// draw within one mask, and baking them would mean a pipeline per nesting depth.
struct StencilOpDesc
{
    VkStencilOp FailOp = VK_STENCIL_OP_KEEP;
    VkStencilOp PassOp = VK_STENCIL_OP_KEEP;
    VkStencilOp DepthFailOp = VK_STENCIL_OP_KEEP;
    VkCompareOp CompareOp = VK_COMPARE_OP_ALWAYS;

    bool operator==(const StencilOpDesc&) const = default;
};

struct GraphicsPipelineDesc
{
    ShaderHandle VertexShader;
    ShaderHandle FragmentShader;
    VkPipelineLayout Layout = VK_NULL_HANDLE;

    std::vector<ShaderSpecializationConstant> FragmentSpecializationConstants;
    std::vector<VertexInputBindingDesc> VertexBindings;
    std::vector<VertexInputAttributeDesc> VertexAttributes;

    VkPrimitiveTopology Topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkCullModeFlags CullMode = VK_CULL_MODE_BACK_BIT;
    VkFrontFace FrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPolygonMode PolygonMode = VK_POLYGON_MODE_FILL;
    // Fragments past the near or far plane take that plane's depth instead of being clipped.
    bool DepthClamp = false;

    bool DepthTest = false;
    bool DepthWrite = false;
    VkCompareOp DepthCompare = kNearestWins;

    bool DepthBiasEnable = false;
    // Positive pushes a fragment away from the eye, negative pulls it nearer.
    float DepthBiasConstantAwayFromEye = 0.0f;
    float DepthBiasSlopeAwayFromEye = 0.0f;

    std::vector<ColorBlendAttachmentDesc> ColorBlend;
    std::vector<VkFormat> ColorFormats;
    VkFormat DepthFormat = VK_FORMAT_UNDEFINED;
    VkFormat StencilFormat = VK_FORMAT_UNDEFINED;

    // Off by default, which is every pipeline that is not drawing or writing an
    // authored UI clip mask.
    bool StencilTest = false;
    StencilOpDesc Stencil{};

    bool operator==(const GraphicsPipelineDesc&) const = default;
};

// What the rasterizer is given: its bias is added to the depth, so its sign is the engine's reversed.
struct RasterDepthBias
{
    float Constant = 0.0f;
    float Slope = 0.0f;
};

[[nodiscard]] RasterDepthBias RasterDepthBiasOf(const GraphicsPipelineDesc& desc);

// A compute pipeline is its shader and its layout; there is no other state.
struct ComputePipelineDesc
{
    ShaderHandle ComputeShader;
    VkPipelineLayout Layout = VK_NULL_HANDLE;

    bool operator==(const ComputePipelineDesc&) const = default;
};

class VulkanPipelineCache
{
public:
    VulkanPipelineCache(LoggingProvider& logging,
                        VulkanDeviceService& device,
                        VulkanShaderCache& shaders);
    ~VulkanPipelineCache();

    VulkanPipelineCache(const VulkanPipelineCache&) = delete;
    VulkanPipelineCache& operator=(const VulkanPipelineCache&) = delete;
    VulkanPipelineCache(VulkanPipelineCache&&) = delete;
    VulkanPipelineCache& operator=(VulkanPipelineCache&&) = delete;

    [[nodiscard]] bool IsValid() const { return Valid; }
    [[nodiscard]] VkPipeline GetGraphicsPipeline(const GraphicsPipelineDesc& desc);
    [[nodiscard]] VkPipeline GetComputePipeline(const ComputePipelineDesc& desc);

private:
    struct Entry
    {
        uint64_t Hash = 0;
        GraphicsPipelineDesc Desc;
        VkPipeline Pipeline = VK_NULL_HANDLE;
    };

    struct ComputeEntry
    {
        ComputePipelineDesc Desc;
        VkPipeline Pipeline = VK_NULL_HANDLE;
    };

    Logger& Log;
    VkDevice Device = VK_NULL_HANDLE;
    VulkanShaderCache* Shaders = nullptr;
    VkPipelineCache DriverCache = VK_NULL_HANDLE;
    bool Valid = false;

    std::vector<Entry> Entries;
    // Linear like Entries: compute pipelines are counted on one hand and the
    // desc compares in two loads, so a hash buys nothing here.
    std::vector<ComputeEntry> ComputeEntries;

    [[nodiscard]] uint64_t HashDesc(const GraphicsPipelineDesc& desc) const;
    [[nodiscard]] VkPipeline CreateGraphicsPipeline(const GraphicsPipelineDesc& desc);
};
