#include <graphics/vulkan/FluidRippleMask.h>

#include <volk.h>

#include <assets/static_mesh/StaticMeshVertex.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanSamplerCache.h>
#include <shaders/kFluidRippleMaskFragSpv.h>
#include <shaders/kFluidRippleMaskVertSpv.h>

#include <algorithm>
#include <cstddef>

namespace
{
constexpr VkFormat kMaskFormat = VK_FORMAT_R8_UNORM;

// Mirrored by MaskPC in fluid_ripple_mask.vert.glsl and fluid_ripple_mask.frag.glsl.
struct MaskPush
{
    Vec4 PlaceU;
    Vec4 PlaceV;
    float IsWater = 1.0f;
};
constexpr VkShaderStageFlags kMaskPushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
static_assert(offsetof(MaskPush, IsWater) == 32);
static_assert(sizeof(MaskPush) <= kGuaranteedPushConstantBytes);

// The row that takes a mesh position to its place along one axis of the mask, from -1 to 1.
Vec4 RowAlong(const Vec3d& axis, int corner, const Mat4& world)
{
    constexpr float texels = static_cast<float>(FluidRippleMask::kTexels);
    constexpr float perMetre = 2.0f / (FluidRippleMap::kTexelMetres * texels);
    const Vec4 placed(axis.X * perMetre, axis.Y * perMetre, axis.Z * perMetre,
                      -2.0f * static_cast<float>(corner) / texels - 1.0f);
    return world.Transposed() * placed;
}
} // namespace

bool FluidRippleMask::Setup(const RendererServices& services)
{
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;
    Shaders = services.Shaders;
    Buffers = services.Buffers;
    if (Device == VK_NULL_HANDLE || Shaders == nullptr || Buffers == nullptr || services.Pipelines == nullptr
        || services.Samplers == nullptr)
        return false;

    Vertex = Shaders->CreateModuleFromSpirv(kFluidRippleMaskVertSpv, kFluidRippleMaskVertSpvWordCount,
                                            "Fluid ripple mask vertex");
    Fragment = Shaders->CreateModuleFromSpirv(kFluidRippleMaskFragSpv, kFluidRippleMaskFragSpvWordCount,
                                              "Fluid ripple mask fragment");
    Store.Setup(services);
    Image = Store.Create(RenderTargetDesc{ .Extent = { kTexels, kTexels },
                                           .ColorFormat = kMaskFormat,
                                           .Read = RenderTargetRead::Bindless,
                                           .Sampler = services.Samplers->GetNearestClamp(),
                                           .DebugName = "fluid_ripple_mask",
                                           .Lifetime = RenderTargetLifetime::WithinFrame });
    if (!BuildLayout())
        return false;
    Pipeline = BuildPipeline(*services.Pipelines);
    return Pipeline != VK_NULL_HANDLE;
}

void FluidRippleMask::Teardown()
{
    Store.Teardown();
    if (Shaders != nullptr)
    {
        Shaders->Destroy(Vertex);
        Shaders->Destroy(Fragment);
    }
    Vertex = {};
    Fragment = {};
    if (Layout != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, Layout, nullptr);
    Layout = VK_NULL_HANDLE;
    Pipeline = VK_NULL_HANDLE;
    Device = VK_NULL_HANDLE;
    Shaders = nullptr;
    Buffers = nullptr;
}

void FluidRippleMask::Evict()
{
    Store.Evict(Image);
}

bool FluidRippleMask::BuildLayout()
{
    const VkPushConstantRange push{ .stageFlags = kMaskPushStages, .offset = 0, .size = sizeof(MaskPush) };
    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.pushConstantRangeCount = 1;
    info.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(Device, &info, nullptr, &Layout) == VK_SUCCESS)
        return true;
    Layout = VK_NULL_HANDLE;
    return false;
}

VkPipeline FluidRippleMask::BuildPipeline(VulkanPipelineCache& pipelines) const
{
    GraphicsPipelineDesc desc{};
    desc.VertexShader = Vertex;
    desc.FragmentShader = Fragment;
    desc.Layout = Layout;
    desc.VertexBindings = { { 0, sizeof(StaticMeshVertex), VK_VERTEX_INPUT_RATE_VERTEX } };
    desc.VertexAttributes = { { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Position) } };
    // Which way round a face looks from above is nothing to it.
    desc.CullMode = VK_CULL_MODE_NONE;
    desc.DepthTest = false;
    desc.DepthWrite = false;
    desc.ColorBlend = { ColorBlendAttachmentDesc{} };
    desc.ColorFormats = { kMaskFormat };
    return pipelines.GetGraphicsPipeline(desc);
}

bool FluidRippleMask::Covers(const FluidRipplePlace& map) const
{
    // Less one texel, as a step looks at the neighbours of the map's own.
    const auto within = [](int toMask) { return toMask >= 1 && toMask < 2 * kMarginTexels; };
    const Vec2i toMask = map.Corner - MaskPlace.Corner;
    return Store.HoldsImages(Image) && MaskPlace.SharesAxesWith(map) && within(toMask.X) && within(toMask.Y);
}

std::optional<FluidRippleMask::View> FluidRippleMask::Cover(const FrameContext& frame, const FluidRipplePlace& map,
                                                            std::span<const FluidRippleSurface> surfaces)
{
    Store.BeginFrame(frame.FrameInFlightIndex);
    const bool stands = Covers(map) && std::ranges::equal(Drawn, surfaces);
    const std::optional<RenderTargetView> target = Store.Acquire(Image);
    if (!target)
        return std::nullopt;
    if (!stands)
    {
        MaskPlace = map;
        MaskPlace.Corner -= Vec2i(kMarginTexels, kMarginTexels);
        Drawn.assign(surfaces.begin(), surfaces.end());
        DrawSurfaces(frame, *target);
    }
    return View{ .TextureIndex = target->BindlessIndex, .ToMask = map.Corner - MaskPlace.Corner };
}

void FluidRippleMask::DrawSurfaces(const FrameContext& frame, const RenderTargetView& target)
{
    RenderTargetSession session(frame.Cmd, target);
    RenderScopeDesc desc{};
    desc.Area.extent = target.Extent;
    desc.Color.View = target.ColorView;
    desc.Color.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    desc.ColorFormat = kMaskFormat;
    const RenderScope scope(frame, desc);

    const VkViewport viewport = ViewportOver(target.Extent);
    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &desc.Area);
    Submitter.Invalidate();
    for (const FluidRippleSurface& surface : Drawn)
    {
        const MeshDrawCommand draw{ .Pipeline = Pipeline,
                                    .VertexBuffer = Buffers->GetBuffer(surface.VertexBuffer),
                                    .IndexBuffer = Buffers->GetBuffer(surface.IndexBuffer),
                                    .IndexCount = surface.IndexCount,
                                    .InstanceCount = 1 };
        if (draw.VertexBuffer == VK_NULL_HANDLE || draw.IndexBuffer == VK_NULL_HANDLE)
            continue;
        const MaskPush push{ .PlaceU = RowAlong(MaskPlace.AlongU, MaskPlace.Corner.X, surface.World),
                             .PlaceV = RowAlong(MaskPlace.AlongV, MaskPlace.Corner.Y, surface.World),
                             .IsWater = surface.IsSolid ? 0.0f : 1.0f };
        vkCmdPushConstants(frame.Cmd, Layout, kMaskPushStages, 0, sizeof(push), &push);
        Submitter.Submit(frame.Cmd, draw);
    }
}
