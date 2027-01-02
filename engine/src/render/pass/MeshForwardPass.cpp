#include <render/pass/MeshForwardPass.h>

#include <volk.h>

#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/PushConstantLimit.h>
#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/RenderTargetSession.h>
#include <graphics/vulkan/VulkanDebugLabels.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/vulkan/VulkanDeviceService.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/RenderFrameHealth.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <graphics/vulkan/VulkanSwapchainService.h>
#include <render/ViewScratchNeeds.h>
#include <render/decal_marks/DecalMarkBuffers.h>
#include <shaders/kMeshForwardFragClipDiscardSpv.h>
#include <shaders/kMeshForwardFragLightImagesClipDiscardSpv.h>
#include <shaders/kMeshForwardFragLightImagesSpv.h>
#include <shaders/kMeshForwardFragSpv.h>
#include <shaders/kMeshForwardVertClipDiscardSpv.h>
#include <shaders/kMeshForwardVertClipDistanceSpv.h>
#include <shaders/kMeshForwardVertSpv.h>
#include <shaders/kMeshPolishedFragSpv.h>
#include <shaders/kOutlineMaskFragClipDiscardSpv.h>
#include <shaders/kOutlineMaskFragSpv.h>
#include <shaders/kOutlineMaskVertClipDiscardSpv.h>
#include <shaders/kOutlineMaskVertClipDistanceSpv.h>
#include <shaders/kOutlineMaskVertSpv.h>
#ifdef SENCHA_ENABLE_RENDER_PROFILING
#include <shaders/kMeshDebugViewFragClipDiscardSpv.h>
#include <shaders/kMeshDebugViewFragLightImagesClipDiscardSpv.h>
#include <shaders/kMeshDebugViewFragLightImagesSpv.h>
#include <shaders/kMeshDebugViewFragSpv.h>
#endif

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace
{
    // What reads the push block: mesh_material_values.glsli.
    constexpr VkShaderStageFlags kPushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    struct DebugViewFragmentVariant
    {
        bool LightImages = false;
        bool ClipDiscard = false;
    };

    // Invalid in a build without render profiling, which has no such shader.
    ShaderHandle CreateDebugViewFragment([[maybe_unused]] VulkanShaderCache& shaders,
                                         [[maybe_unused]] DebugViewFragmentVariant variant)
    {
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        if (variant.LightImages)
            return variant.ClipDiscard
                ? shaders.CreateModuleFromSpirv(kMeshDebugViewFragLightImagesClipDiscardSpv,
                                                kMeshDebugViewFragLightImagesClipDiscardSpvWordCount,
                                                "Mesh debug-view fragment, light images, clip discard")
                : shaders.CreateModuleFromSpirv(kMeshDebugViewFragLightImagesSpv,
                                                kMeshDebugViewFragLightImagesSpvWordCount,
                                                "Mesh debug-view fragment, light images");
        return variant.ClipDiscard
            ? shaders.CreateModuleFromSpirv(kMeshDebugViewFragClipDiscardSpv,
                                            kMeshDebugViewFragClipDiscardSpvWordCount,
                                            "Mesh debug-view fragment, clip discard")
            : shaders.CreateModuleFromSpirv(kMeshDebugViewFragSpv, kMeshDebugViewFragSpvWordCount,
                                            "Mesh debug-view fragment");
#else
        return {};
#endif
    }

    // The vertex interface every forward mesh pipeline shares. The lit, unlit,
    // debug-view, and overdraw pipelines differ only in shading and blend
    // state, so the binding and attribute layout is described once: adding a
    // vertex attribute is one edit, not one edit per pipeline family.
    GraphicsPipelineDesc MakeMeshPipelineBase(ShaderHandle vertexShader,
                                              VkPipelineLayout layout)
    {
        GraphicsPipelineDesc base{};
        base.VertexShader = vertexShader;
        base.Layout = layout;
        base.VertexBindings = {
            { 0, sizeof(StaticMeshVertex), VK_VERTEX_INPUT_RATE_VERTEX },
            { 1, sizeof(MeshInstanceData), VK_VERTEX_INPUT_RATE_INSTANCE },
        };
        base.VertexAttributes = {
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Position) },
            { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Normal) },
            { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(StaticMeshVertex, Uv0) },
            { 3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshInstanceData, World) },
            { 4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshInstanceData, World) + 16 },
            { 5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshInstanceData, World) + 32 },
            { 6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshInstanceData, World) + 48 },
            { 7, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(StaticMeshVertex, Tangent) },
            { 8, 0, VK_FORMAT_R16G16_UNORM, offsetof(StaticMeshVertex, LightmapU) },
            { 9, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(MeshInstanceData, LightmapScaleBias) },
        };
        base.FrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        base.DepthCompare = kNearestWins;
        return base;
    }

    // Alpha composites as over too, so a target that started opaque stays opaque
    // and the editor's UI composite cannot see through the viewport.
    ColorBlendAttachmentDesc PremultipliedOver()
    {
        ColorBlendAttachmentDesc blend{};
        blend.BlendEnable = true;
        blend.SrcColor = VK_BLEND_FACTOR_ONE;
        blend.DstColor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.SrcAlpha = VK_BLEND_FACTOR_ONE;
        blend.DstAlpha = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        return blend;
    }

    // MESH_DRAWN_IN_PART in mesh_material.glsli.
    ShaderSpecializationConstant DrawnInPartConstant(MeshDrawVariant variant)
    {
        return { .Id = 3, .Value = static_cast<std::uint32_t>(variant.DrawnInPart) };
    }

    ShaderSpecializationConstant ReflectionSourceConstant(MeshDrawVariant variant)
    {
        return { .Id = 4, .Value = static_cast<std::uint32_t>(variant.Reflections) };
    }

    GraphicsPipelineDesc MakeShadedPipeline(ShaderHandle vertexShader, ShaderHandle fragmentShader,
                                            VkPipelineLayout layout, const FrameContext& frame,
                                            std::size_t pipelineId, MeshDrawVariant variant, MeshLayer layer)
    {
        GraphicsPipelineDesc desc = MeshLayerPipelineState(layer, pipelineId, variant);
        desc.VertexShader = vertexShader;
        desc.FragmentShader = fragmentShader;
        desc.Layout = layout;
        desc.ColorFormats = { frame.TargetFormat };
        desc.DepthFormat = frame.DepthFormat;
        desc.StencilFormat = frame.StencilFormat;
        return desc;
    }

    // The items come farthest first and each covers what it is drawn over, so the nearest is what stays.
    void CoverWithoutDepth(GraphicsPipelineDesc& desc)
    {
        desc.DepthTest = false;
        desc.ColorBlend = { ColorBlendAttachmentDesc{} };
    }

    // The layer's depth test passes where the depth is equal, so this draws over the same surface; and only as much of
    // the colour as the decals on it leave to be seen.
    void AddToUncoveredSurface(GraphicsPipelineDesc& desc)
    {
        desc.DepthWrite = false;
        ColorBlendAttachmentDesc blend{};
        blend.BlendEnable = true;
        blend.SrcColor = VK_BLEND_FACTOR_DST_ALPHA;
        blend.DstColor = VK_BLEND_FACTOR_ONE;
        blend.SrcAlpha = VK_BLEND_FACTOR_ZERO;
        blend.DstAlpha = VK_BLEND_FACTOR_ONE;
        desc.ColorBlend = { blend };
    }

    [[nodiscard]] bool HasPolishedStage(const RenderQueueItem& item, const MaterialCache& materials)
    {
        const Material* material = item.MayBePolished ? materials.Get(item.Material) : nullptr;
        if (material == nullptr)
            return false;
        const MaterialShaderType* shader = materials.Shaders().Get(material->Shader);
        return shader == nullptr || !shader->PolishedFragmentSpirv.empty();
    }

    MeshLayer LayerOf(ShaderPassId pass)
    {
        switch (pass)
        {
            case ShaderPassId::ForwardOpaque: return MeshLayer::Opaque;
            case ShaderPassId::ForwardDecal: return MeshLayer::Decal;
            case ShaderPassId::ForwardTransparent: return MeshLayer::Blended;
        }
        return MeshLayer::Opaque;
    }

    const char* ShadedPipelineName(MeshLayer layer, std::size_t pipelineId)
    {
        static constexpr const char* kOpaque[kOpaquePipelineCount] = {
            "Forward/StandardLitBack",
            "Forward/StandardLitDoubleSided",
            "Forward/UnlitBack",
            "Forward/UnlitDoubleSided",
            "Forward/StandardLitBackMasked",
            "Forward/StandardLitDoubleSidedMasked",
            "Forward/UnlitBackMasked",
            "Forward/UnlitDoubleSidedMasked",
        };
        static constexpr const char* kDecal[kOverOpaquePipelineCount] = {
            "Forward/DecalLitBack",
            "Forward/DecalLitDoubleSided",
            "Forward/DecalUnlitBack",
            "Forward/DecalUnlitDoubleSided",
        };
        static constexpr const char* kBlended[kOverOpaquePipelineCount] = {
            "Forward/TransparentLitBack",
            "Forward/TransparentLitDoubleSided",
            "Forward/TransparentUnlitBack",
            "Forward/TransparentUnlitDoubleSided",
        };
        switch (layer)
        {
            case MeshLayer::Opaque: return kOpaque[pipelineId];
            case MeshLayer::Decal: return kDecal[pipelineId];
            case MeshLayer::Blended: return kBlended[pipelineId];
        }
        return "";
    }

    VkPipeline BuildNamed(VulkanPipelineCache& pipelines, VkDevice device, const GraphicsPipelineDesc& desc,
                          const char* name)
    {
        const VkPipeline pipeline = pipelines.GetGraphicsPipeline(desc);
        if (pipeline != VK_NULL_HANDLE)
            VulkanDebugLabels::NameObject(device, VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<std::uint64_t>(pipeline),
                                          name);
        return pipeline;
    }

    MeshPushConstants MakePushConstants(const Material& material, const RenderQueueItem& item, Vec4 scale,
                                        const MaterialCache& materials)
    {
        MeshPushConstants push{};
        // A decal's glow is scaled by its alpha as its colour is, so a fading mark loses both together.
        const float opacity = item.Mark.has_value() ? item.Mark->Opacity : 1.0f;
        push.BaseColor = Vec4{ material.BaseColor.X * scale.X, material.BaseColor.Y * scale.Y,
                               material.BaseColor.Z * scale.Z, material.BaseColor.W * scale.W * opacity };
        push.EmissiveFactor = Vec4(material.EmissiveFactor.X, material.EmissiveFactor.Y,
                                   material.EmissiveFactor.Z, material.EmissiveStrength);
        push.NormalScale = material.NormalScale;
        push.RoughnessFactor = material.RoughnessFactor;
        push.MetallicFactor = material.MetallicFactor;
        push.SpecularIntensity = material.SpecularIntensity;
        const TargetTextureTable& targets = materials.TargetTextures();
        // A slot naming a target samples what its writer published this frame.
        push.BaseColorTextureIndex = targets.Resolve(material.BaseColorTextureIndex);
        push.NormalTextureIndex = targets.Resolve(material.NormalTextureIndex);
        push.OrmTextureIndex = targets.Resolve(material.OrmTextureIndex);
        push.EmissiveTextureIndex = targets.Resolve(material.EmissiveTextureIndex);
        push.ReceiveShadows = material.ReceiveShadows ? 1u : 0u;
        push.LightmapTextureIndex = item.LightmapTextureIndex;
        push.AoTextureIndex = item.AoTextureIndex;
        push.AlphaCutoff = material.AlphaCutoff;
        push.Params = ShaderParamsOf(material, materials.Shaders().Get(material.Shader), item.Sweep);
        push.OpeningCutMask = item.OpeningCutMask;
        push.TintCovering = item.Tint.Covering;
        push.TintGlow = item.Tint.Glow;
        return push;
    }
} // namespace

GraphicsPipelineDesc MeshLayerPipelineState(MeshLayer layer, std::size_t pipelineId, MeshDrawVariant variant)
{
    const auto has = [pipelineId](std::uint8_t bit) { return (pipelineId & bit) != 0 ? 1u : 0u; };
    const bool decal = layer == MeshLayer::Decal;
    const bool drawsOver = layer != MeshLayer::Opaque;
    GraphicsPipelineDesc desc = MakeMeshPipelineBase({}, VK_NULL_HANDLE);
    desc.DepthTest = true;
    desc.DepthWrite = !drawsOver;
    desc.ColorBlend = { drawsOver ? PremultipliedOver() : ColorBlendAttachmentDesc{} };
    if (decal)
    {
        // The alpha goes on saying how much of the surface under it still shows.
        desc.ColorBlend[0].SrcAlpha = VK_BLEND_FACTOR_ZERO;
        desc.DepthBiasEnable = true;
        desc.DepthBiasConstantAwayFromEye = -OverlayDepthBias::StepsTowardEye;
        desc.DepthBiasSlopeAwayFromEye = -OverlayDepthBias::DecalSlopeTowardEye;
    }
    desc.FragmentSpecializationConstants = {
        ShaderSpecializationConstant{ .Id = 0, .Value = has(kOpaquePipelineUnlitBit) },
        ShaderSpecializationConstant{ .Id = 1, .Value = has(kOpaquePipelineMaskedBit) },
        ShaderSpecializationConstant{ .Id = kMaterialCompositeConstant,
                                      .Value = static_cast<std::uint32_t>(CompositeOf(layer)) },
        DrawnInPartConstant(variant),
        ReflectionSourceConstant(variant),
    };
    desc.CullMode = has(kOpaquePipelineDoubleSidedBit) != 0 ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
    return desc;
}

static_assert(offsetof(MeshPushConstants, BaseColor) == 0);
static_assert(offsetof(MeshPushConstants, EmissiveFactor) == 16);
static_assert(offsetof(MeshPushConstants, NormalScale) == 32);
static_assert(offsetof(MeshPushConstants, RoughnessFactor) == 36);
static_assert(offsetof(MeshPushConstants, MetallicFactor) == 40);
static_assert(offsetof(MeshPushConstants, SpecularIntensity) == 44);
static_assert(offsetof(MeshPushConstants, BaseColorTextureIndex) == 48);
static_assert(offsetof(MeshPushConstants, NormalTextureIndex) == 52);
static_assert(offsetof(MeshPushConstants, OrmTextureIndex) == 56);
static_assert(offsetof(MeshPushConstants, EmissiveTextureIndex) == 60);
static_assert(offsetof(MeshPushConstants, ReceiveShadows) == 64);
static_assert(offsetof(MeshPushConstants, LightmapTextureIndex) == 68);
static_assert(offsetof(MeshPushConstants, AoTextureIndex) == 72);
static_assert(offsetof(MeshPushConstants, AlphaCutoff) == 76);
static_assert(offsetof(MeshPushConstants, Params) == 80);
static_assert(offsetof(MeshPushConstants, OpeningCutMask) == 112);
static_assert(offsetof(MeshPushConstants, TintCovering) == 116);
static_assert(offsetof(MeshPushConstants, TintGlow) == 120);
static_assert(sizeof(MeshPushConstants) == 124);
static_assert(sizeof(MeshPushConstants) <= kGuaranteedPushConstantBytes);

static_assert(offsetof(MeshInstanceData, World) == 0);
static_assert(offsetof(MeshInstanceData, LightmapScaleBias) == 64);
static_assert(sizeof(MeshInstanceData) == 80);

void MeshForwardPass::Setup(const RendererServices& services, LightBindings& bindings)
{
    Buffers = services.Buffers;
    Descriptors = services.Descriptors;
    Scratch = services.Scratch;
    Health = services.Health;
    Pipelines = services.Pipelines;
    Shaders = services.Shaders;
    Bindings = &bindings;
    Log = services.Logging != nullptr
        ? &services.Logging->GetLogger<MeshForwardPass>() : nullptr;
    Device = services.Device != nullptr ? services.Device->GetDevice() : VK_NULL_HANDLE;

    ClipMethod = MeshClipMethodOf(services.Device);
    ShaderSets[0] = ForwardShaders{
        .Vertex = Shaders->CreateModuleFromSpirv(kMeshForwardVertSpv, kMeshForwardVertSpvWordCount,
                                                 "Mesh forward vertex"),
        .Fragment = Shaders->CreateModuleFromSpirv(kMeshForwardFragSpv, kMeshForwardFragSpvWordCount,
                                                   "Mesh forward fragment"),
        .OutlineMaskVertex = Shaders->CreateModuleFromSpirv(kOutlineMaskVertSpv, kOutlineMaskVertSpvWordCount,
                                                            "Outline mask vertex"),
        .OutlineMaskFragment = Shaders->CreateModuleFromSpirv(kOutlineMaskFragSpv, kOutlineMaskFragSpvWordCount,
                                                              "Outline mask fragment"),
        .DebugFragment = CreateDebugViewFragment(*Shaders, {}),
    };

    // Without valid lighting bindings there is no legal set-2 layout to
    // build against; leaving PipelineLayout null keeps Draw inert.
    if (!bindings.IsValid())
    {
        // The shadow feature warns when its bindings fail to set up, but this
        // is where the consequence lands: no forward geometry at all.
        if (Log != nullptr)
            Log->Error("Lighting bindings are invalid; the forward pass is inert "
                       "and no mesh geometry will draw");
        return;
    }

    VkPushConstantRange push{};
    push.stageFlags = kPushStages;
    push.offset = 0;
    push.size = sizeof(MeshPushConstants);

    const VkDescriptorSetLayout setLayouts[] = {
        Descriptors->GetFrameSetLayout(),
        Descriptors->GetBindlessSetLayout(),
        bindings.GetSetLayout(),
    };
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 3;
    layoutInfo.pSetLayouts = setLayouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(Device, &layoutInfo, nullptr, &PipelineLayout) != VK_SUCCESS)
    {
        PipelineLayout = VK_NULL_HANDLE;
        if (Log != nullptr)
            Log->Error("Forward pipeline layout creation failed; the pass is inert");
    }

    Descriptors->RequireFrameUniformRange(sizeof(MeshViewUniforms));

    // Compiling the pipelines takes tens of milliseconds: a hitch if left to the first draw.
    if (PipelineLayout != VK_NULL_HANDLE && services.Swapchain != nullptr)
    {
        const FrameContext prewarm = SceneScopeFormats(services);
        if (prewarm.TargetFormat != VK_FORMAT_UNDEFINED
            && prewarm.DepthFormat != VK_FORMAT_UNDEFINED)
        {
            (void)EnsureShadedPipelines(prewarm, MeshLayer::Opaque, {});
            (void)EnsureShadedPipelines(prewarm, MeshLayer::Decal, {});
        }
    }
}

bool MeshForwardPass::ForwardShaders::Complete() const
{
    return Vertex.IsValid() && Fragment.IsValid() && OutlineMaskVertex.IsValid() && OutlineMaskFragment.IsValid()
        && (DebugFragment.IsValid() || !RenderDebugViewsAreBuilt());
}

bool MeshForwardPass::LightImageShaders::Complete() const
{
    return Fragment.IsValid() && (DebugFragment.IsValid() || !RenderDebugViewsAreBuilt());
}

bool MeshForwardPass::EnsureDrawnInPartShaders()
{
    ForwardShaders& drawnInPart = ShaderSets[1];
    if (drawnInPart.Complete())
        return true;
    const bool distance = ClipMethod == MeshClipMethod::ClipDistance;
    drawnInPart = ForwardShaders{
        .Vertex = distance ? Shaders->CreateModuleFromSpirv(kMeshForwardVertClipDistanceSpv,
                                                            kMeshForwardVertClipDistanceSpvWordCount,
                                                            "Mesh forward vertex, clip distance")
                           : Shaders->CreateModuleFromSpirv(kMeshForwardVertClipDiscardSpv,
                                                            kMeshForwardVertClipDiscardSpvWordCount,
                                                            "Mesh forward vertex, clip discard"),
        .Fragment = distance ? Shaders->CreateModuleFromSpirv(kMeshForwardFragSpv, kMeshForwardFragSpvWordCount,
                                                              "Mesh forward fragment")
                             : Shaders->CreateModuleFromSpirv(kMeshForwardFragClipDiscardSpv,
                                                              kMeshForwardFragClipDiscardSpvWordCount,
                                                              "Mesh forward fragment, clip discard"),
        .OutlineMaskVertex = distance ? Shaders->CreateModuleFromSpirv(kOutlineMaskVertClipDistanceSpv,
                                                                       kOutlineMaskVertClipDistanceSpvWordCount,
                                                                       "Outline mask vertex, clip distance")
                                      : Shaders->CreateModuleFromSpirv(kOutlineMaskVertClipDiscardSpv,
                                                                       kOutlineMaskVertClipDiscardSpvWordCount,
                                                                       "Outline mask vertex, clip discard"),
        .OutlineMaskFragment = distance ? Shaders->CreateModuleFromSpirv(kOutlineMaskFragSpv,
                                                                         kOutlineMaskFragSpvWordCount,
                                                                         "Outline mask fragment")
                                        : Shaders->CreateModuleFromSpirv(kOutlineMaskFragClipDiscardSpv,
                                                                         kOutlineMaskFragClipDiscardSpvWordCount,
                                                                         "Outline mask fragment, clip discard"),
        .DebugFragment = CreateDebugViewFragment(*Shaders, { .ClipDiscard = !distance }),
    };
    if (drawnInPart.Complete())
        return true;
    DestroyShaders(1);
    return false;
}

bool MeshForwardPass::EnsureLightImageShaders()
{
    if (LightImageShaderSets[0].Complete() && LightImageShaderSets[1].Complete())
        return true;
    const bool distance = ClipMethod == MeshClipMethod::ClipDistance;
    for (std::size_t inPart = 0; inPart < kClipVariantCount; ++inPart)
    {
        const bool discard = inPart == 1 && !distance;
        LightImageShaderSets[inPart] = LightImageShaders{
            .Fragment = discard ? Shaders->CreateModuleFromSpirv(kMeshForwardFragLightImagesClipDiscardSpv,
                                                                 kMeshForwardFragLightImagesClipDiscardSpvWordCount,
                                                                 "Mesh forward fragment, light images, clip discard")
                                : Shaders->CreateModuleFromSpirv(kMeshForwardFragLightImagesSpv,
                                                                 kMeshForwardFragLightImagesSpvWordCount,
                                                                 "Mesh forward fragment, light images"),
            .DebugFragment = CreateDebugViewFragment(*Shaders, { .LightImages = true, .ClipDiscard = discard }),
        };
    }
    if (LightImageShaderSets[0].Complete() && LightImageShaderSets[1].Complete())
        return true;
    DestroyLightImageShaders();
    return false;
}

void MeshForwardPass::DestroyLightImageShaders()
{
    for (LightImageShaders& set : LightImageShaderSets)
    {
        Shaders->Destroy(set.Fragment);
        Shaders->Destroy(set.DebugFragment);
        set = {};
    }
}

void MeshForwardPass::DestroyShaders(std::size_t inPart)
{
    ForwardShaders& set = ShaderSets[inPart];
    Shaders->Destroy(set.Vertex);
    Shaders->Destroy(set.Fragment);
    Shaders->Destroy(set.OutlineMaskVertex);
    Shaders->Destroy(set.OutlineMaskFragment);
    Shaders->Destroy(set.DebugFragment);
    set = {};
}

bool MeshForwardPass::EnsureShadedPipelines(const FrameContext& frame, MeshLayer layer, MeshDrawVariant variant)
{
    const ForwardShaders& shaders = ShaderSets[variant.DrawnInPart];
    const ShaderHandle fragment =
        variant.LightImages != 0 ? LightImageShaderSets[variant.DrawnInPart].Fragment : shaders.Fragment;
    const auto build = [&](std::size_t pipelineId) {
        return BuildNamed(*Pipelines, Device,
                          MakeShadedPipeline(shaders.Vertex, fragment, PipelineLayout, frame, pipelineId, variant, layer),
                          ShadedPipelineName(layer, pipelineId));
    };
    LayerPipelines& pipelines = ShadedPipelines[variant.LightImages][variant.Reflections];
    return pipelines.Ensure(layer, variant.DrawnInPart, frame.AttachmentFormats(), build);
}

bool MeshForwardPass::EnsureOutlineMaskPipelines(const FrameContext& frame, std::size_t inPart)
{
    static constexpr const char* kNames[kDebugPipelineCount] = {
        "Forward/OutlineMaskBack",
        "Forward/OutlineMaskDoubleSided",
        "Forward/OutlineMaskBackMasked",
        "Forward/OutlineMaskDoubleSidedMasked",
    };
    const ForwardShaders& shaders = ShaderSets[inPart];
    return OutlineMaskPipelines[inPart].Ensure(
        frame.AttachmentFormats(),
        [&](std::size_t index) {
            GraphicsPipelineDesc desc = MakeMeshPipelineBase(shaders.OutlineMaskVertex, PipelineLayout);
            std::erase_if(desc.VertexAttributes, [](const auto& attribute) { return attribute.Location >= 7; });
            desc.FragmentShader = shaders.OutlineMaskFragment;
            // Only the front-most surface writes: tested against the scene's depth,
            // with the scene's writes left as they are.
            desc.DepthTest = true;
            desc.DepthWrite = false;
            desc.DepthCompare = kNearestWins;
            desc.ColorBlend = { ColorBlendAttachmentDesc{} };
            desc.ColorFormats = { frame.TargetFormat };
            desc.DepthFormat = frame.DepthFormat;
            desc.StencilFormat = frame.StencilFormat;
            const bool doubleSided = (index & 1u) != 0;
            const bool masked = (index & 2u) != 0;
            desc.FragmentSpecializationConstants = {
                ShaderSpecializationConstant{ .Id = 1, .Value = masked ? 1u : 0u },
                DrawnInPartConstant({ .DrawnInPart = inPart }),
            };
            desc.CullMode = doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
            return BuildNamed(*Pipelines, Device, desc, kNames[index]);
        });
}

bool MeshForwardPass::EnsureDebugPipelines(const FrameContext& frame, bool overdraw, MeshDrawVariant variant)
{
    static constexpr const char* kDebugNames[kDebugPipelineCount] = {
        "Forward/DebugBack",
        "Forward/DebugDoubleSided",
        "Forward/DebugBackMasked",
        "Forward/DebugDoubleSidedMasked",
    };
    static constexpr const char* kOverdrawNames[kDebugPipelineCount] = {
        "Forward/OverdrawBack",
        "Forward/OverdrawDoubleSided",
        "Forward/OverdrawBackMasked",
        "Forward/OverdrawDoubleSidedMasked",
    };

    // Overdraw counts fragments rather than shading them, so it drops the
    // depth test and blends additively; the two families are otherwise the
    // same debug shader over the same cull axis.
    const std::size_t inPart = variant.DrawnInPart;
    const ShaderHandle fragment = variant.LightImages != 0 && !overdraw ? LightImageShaderSets[inPart].DebugFragment
                                                                         : ShaderSets[inPart].DebugFragment;
    auto build = [&](std::size_t index) {
        GraphicsPipelineDesc desc = MakeMeshPipelineBase(ShaderSets[inPart].Vertex, PipelineLayout);
        desc.FragmentShader = fragment;
        desc.DepthTest = !overdraw;
        desc.DepthWrite = !overdraw;
        ColorBlendAttachmentDesc blend{};
        if (overdraw)
        {
            blend.BlendEnable = true;
            blend.SrcColor = VK_BLEND_FACTOR_ONE;
            blend.DstColor = VK_BLEND_FACTOR_ONE;
            blend.SrcAlpha = VK_BLEND_FACTOR_ZERO;
            blend.DstAlpha = VK_BLEND_FACTOR_ONE;
        }
        desc.ColorBlend = { blend };
        desc.ColorFormats = { frame.TargetFormat };
        desc.DepthFormat = frame.DepthFormat;
        desc.StencilFormat = frame.StencilFormat;
        desc.CullMode = (index & 1u) != 0 ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
        // No lit or unlit constant: the debug shader has no such variant.
        desc.FragmentSpecializationConstants = {
            ShaderSpecializationConstant{ .Id = 1, .Value = (index & 2u) != 0 ? 1u : 0u },
            DrawnInPartConstant(variant),
        };
        return BuildNamed(*Pipelines, Device, desc, overdraw ? kOverdrawNames[index] : kDebugNames[index]);
    };

    const AttachmentFormatKey key = frame.AttachmentFormats();
    return overdraw ? OverdrawPipelines[inPart].Ensure(key, build)
                    : DebugPipelines[variant.LightImages][inPart].Ensure(key, build);
}

bool MeshForwardPass::EnsureVariant(const FrameContext& frame, MeshLayer layer, MeshDrawVariant variant)
{
    if (ActiveOutlineSlot != 0)
        return EnsureOutlineMaskPipelines(frame, variant.DrawnInPart);
    if (ActiveDebugView != RenderDebugView::None)
        return EnsureDebugPipelines(frame, ActiveDebugView == RenderDebugView::Overdraw, variant);
    return EnsureShadedPipelines(frame, layer, variant);
}

bool MeshForwardPass::EnsureVariantOfEveryLayer(const FrameContext& frame, MeshDrawVariant variant)
{
    return EnsureVariant(frame, MeshLayer::Opaque, variant) && EnsureVariant(frame, MeshLayer::Decal, variant)
        && EnsureVariant(frame, MeshLayer::Blended, variant);
}

bool MeshForwardPass::EnsureVariantWholeAndInPart(const FrameContext& frame, MeshDrawVariant variant)
{
    MeshDrawVariant inPart = variant;
    inPart.DrawnInPart = 1;
    return EnsureVariantOfEveryLayer(frame, variant)
        && (DrawnInPartFamily != OnDemandFamilyState::Ready || EnsureVariantOfEveryLayer(frame, inPart));
}

void MeshForwardPass::RecordOnDemandBuild(OnDemandFamilyState& family, bool built, std::string_view failure) const
{
    family = built ? OnDemandFamilyState::Ready : OnDemandFamilyState::Failed;
    if (!built && Log != nullptr)
        Log->Error("{}", failure);
}

bool MeshForwardPass::EnsureFamilies(const FrameContext& frame, const DrawContext& ctx, MeshLayer layer)
{
    ViewVariant = {};
    if (!EnsureVariant(frame, layer, {}))
        return false;

    EnsureDrawnInPartFamily(frame, ctx.Queue);
    EnsureLightImageFamily(frame, ctx.Lights);
    EnsureRoomReflectionFamily(frame, ctx.Lights);
    return true;
}

void MeshForwardPass::EnsureDrawnInPartFamily(const FrameContext& frame, const RenderQueue& queue)
{
    const bool mayDraw = queue.HasItemsDrawnInPart() || queue.LinksActive();
    if (!mayDraw || DrawnInPartFamily == OnDemandFamilyState::Failed)
        return;
    RecordOnDemandBuild(DrawnInPartFamily,
                        EnsureDrawnInPartShaders() && EnsureVariantOfEveryLayer(frame, { .DrawnInPart = 1 }),
                        "The pipelines for meshes drawn in part did not build; halves of meshes straddling links draw "
                        "whole, and so do the walls links' openings lie on");
}

void MeshForwardPass::EnsureLightImageFamily(const FrameContext& frame, const RenderLightSet& lights)
{
    if (!NeedsLightImageFamily(lights) || LightImageFamily == OnDemandFamilyState::Failed)
        return;
    const bool built = EnsureLightImageShaders() && EnsureVariantWholeAndInPart(frame, { .LightImages = 1 });
    RecordOnDemandBuild(LightImageFamily, built,
                        "The light image pipelines did not build; light carried through links is not drawn");
    ViewVariant.LightImages = built ? LightImageVariantOf(lights) : 0u;
}

// Ready says that none failed. A debug view and an outline have none, so a later view may still build them.
void MeshForwardPass::EnsureRoomReflectionFamily(const FrameContext& frame, const RenderLightSet& lights)
{
    if (!lights.NeedsReflectionPipelines || RoomReflectionFamily == OnDemandFamilyState::Failed)
        return;
    const bool built = EnsureVariantWholeAndInPart(frame, { .Reflections = ReflectionSource::Rooms })
                    && (LightImageFamily != OnDemandFamilyState::Ready
                        || EnsureVariantWholeAndInPart(frame, { .LightImages = 1, .Reflections = ReflectionSource::Rooms }));
    RecordOnDemandBuild(RoomReflectionFamily, built,
                        "The pipelines that reflect rooms did not build; surfaces reflect nothing");
    ViewVariant.Reflections = built ? ReflectionSource::Rooms : ReflectionSource::Nothing;
}

std::optional<VkDeviceSize> MeshForwardPass::UploadViewUniforms(const FrameContext& frame, const DrawContext& ctx,
                                                               ScratchTag tag)
{
    MeshViewUniforms uniforms = MeshViewUniformsOf(frame, ctx.Camera, ctx.Lights);
    uniforms.DebugView = static_cast<std::uint32_t>(ActiveDebugView);
    uniforms.OutlineStyleSlot = ActiveOutlineSlot;
    if (Ripples != nullptr)
    {
        uniforms.FluidRippleIndex = Ripples->TextureIndex;
        uniforms.FluidRippleU = Ripples->U;
        uniforms.FluidRippleV = Ripples->V;
    }
    return UploadMeshViewUniforms(*Scratch, tag, uniforms, ctx.Queue.OpeningCuts());
}

ScratchTag MeshForwardPass::InstancesTag(MeshLayer layer) const
{
    if (ActiveOutlineSlot != 0)
        return ScratchTag::OutlineInstanceData;
    return layer == MeshLayer::Decal ? ScratchTag::DecalInstanceData : ScratchTag::ForwardInstanceData;
}

uint32_t MeshForwardPass::InstancesAllowed(MeshLayer layer, uint32_t asked) const
{
    return layer == MeshLayer::Decal ? DecalsThatFit(Scratch->Room(), RoomKeptForBlended, asked) : asked;
}

uint32_t MeshForwardPass::BindInstanceStream(const FrameContext& frame, ScratchTag tag,
                                             std::span<const RenderQueueItem> items, std::span<const uint32_t> order)
{
    const auto stream = Scratch->AllocateVertexElements(static_cast<uint32_t>(order.size()), sizeof(MeshInstanceData), tag);
    if (!stream.IsValid())
        return 0;

    auto* instances = static_cast<MeshInstanceData*>(stream.Grant.Mapped);
    for (uint32_t i = 0; i < stream.Count; ++i)
    {
        const RenderQueueItem& item = items[order[i]];
        instances[i].World = InstanceWorldWithClipPlane(item.WorldMatrix, DrawnClipPlane(item)).Transposed();
        instances[i].LightmapScaleBias = item.LightmapScaleBias;
    }

    const VkBuffer instanceBuffer = Buffers->GetBuffer(stream.Grant.Buffer);
    vkCmdBindVertexBuffers(frame.Cmd, 1, 1, &instanceBuffer, &stream.Grant.Offset);
    return stream.Count;
}

void MeshForwardPass::CountUndrawn(MeshLayer layer, uint32_t asked, uint32_t streamed)
{
    const uint32_t undrawn = asked - streamed;
    if (layer == MeshLayer::Decal)
    {
        if (Health != nullptr)
            Health->DecalsDropped += undrawn;
        return;
    }
    const bool skipped = streamed == 0;
    Stats.Skipped = Stats.Skipped || skipped;
    Stats.InstancesDropped += undrawn;
    if (Health == nullptr)
        return;
    Health->InstancesDropped += undrawn;
    Health->PassesSkipped += skipped ? 1u : 0u;
}

void MeshForwardPass::BindFrameState(const FrameContext& frame, VkDeviceSize uniformOffset)
{
    const VkViewport viewport = ViewportOver(frame.TargetExtent);

    const VkRect2D scissor = ScissorOf(frame);

    vkCmdSetViewport(frame.Cmd, 0, 1, &viewport);
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);

    const uint32_t dynamicOffset = static_cast<uint32_t>(uniformOffset);
    const VkDescriptorSet frameSet = Descriptors->GetFrameSet();
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineLayout,
                            0, 1, &frameSet, 1, &dynamicOffset);
    const VkDescriptorSet bindlessSet = Descriptors->GetBindlessSet();
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineLayout,
                            1, 1, &bindlessSet, 0, nullptr);
    const VkDescriptorSet lightingSet = Bindings->GetSet();
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineLayout,
                            2, 1, &lightingSet, 0, nullptr);
}

// Outline and debug views show the surface, so they ignore blending and material shaders.
VkPipeline MeshForwardPass::SelectPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                           const Material& material, const RenderQueueItem& item, MeshLayer layer)
{
    const MeshDrawVariant variant = VariantOf(item);
    if (ActiveOutlineSlot != 0)
        return OutlineMaskPipelines[variant.DrawnInPart].Get(DebugPipelineIndex(item.Pipeline));
    if (ActiveDebugView != RenderDebugView::None)
        return (ActiveDebugView == RenderDebugView::Overdraw ? OverdrawPipelines[variant.DrawnInPart]
                                                             : DebugPipelines[variant.LightImages][variant.DrawnInPart])
            .Get(DebugPipelineIndex(item.Pipeline));
    if (DrawsWithMaterialShader(material, item))
        if (const VkPipeline custom = MaterialShaderPipeline(frame, shaders, material.Shader, item.Pipeline, variant, layer);
            custom != VK_NULL_HANDLE)
            return custom;
    LayerPipelines& pipelines = ShadedPipelines[variant.LightImages][variant.Reflections];
    return pipelines.Get(layer, variant.DrawnInPart, item.Pipeline);
}

bool MeshForwardPass::CutsWithoutFragmentStage(const RenderQueueItem& item) const
{
    return !DrawnClipPlane(item) || ClipMethod == MeshClipMethod::ClipDistance;
}

bool MeshForwardPass::DrawsWithMaterialShader(const Material& material, const RenderQueueItem& item) const
{
    return material.Shader.IsValid() && CutsWithoutFragmentStage(item);
}

bool MeshForwardPass::HasMirroredStage(const DrawContext& ctx, const RenderQueueItem& item) const
{
    const Material* material = ctx.Materials.Get(item.Material);
    if (material == nullptr || !DrawsWithMaterialShader(*material, item))
        return false;
    const MaterialShaderType* shader = ctx.Materials.Shaders().Get(material->Shader);
    return shader != nullptr && shader->Reads.Mirrored;
}

MeshForwardPass::MaterialShaderFamily* MeshForwardPass::MaterialFamilyOf(const MaterialShaderCatalog& shaders,
                                                                         MaterialShaderId id)
{
    if (shaders.Stamp() != MaterialShaderStamp)
    {
        ReleaseMaterialShaderFamilies();
        MaterialShaderStamp = shaders.Stamp();
    }
    if (shaders.Get(id) == nullptr)
        return nullptr;
    if (MaterialShaderFamilies.size() < shaders.Count())
        MaterialShaderFamilies.resize(shaders.Count());
    MaterialShaderFamily& family = MaterialShaderFamilies[id.Value - 1];
    return family.Failed ? nullptr : &family;
}

VkPipeline MeshForwardPass::MaterialShaderPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                                   MaterialShaderId id, OpaquePipelineId pipelineId,
                                                   MeshDrawVariant variant, MeshLayer layer)
{
    MaterialShaderFamily* const known = MaterialFamilyOf(shaders, id);
    if (known == nullptr)
        return VK_NULL_HANDLE;
    MaterialShaderFamily& family = *known;
    const MaterialShaderType* const type = shaders.Get(id);
    if (type->Reads.Mirrored && frame.MirroredBindless != UINT32_MAX)
        variant.Reflections = ReflectionSource::MirroredImage;
    const MaterialPipelineKey key{ frame.AttachmentFormats(), layer, variant.DrawnInPart, variant.Reflections, pipelineId };
    const VkPipeline pipeline = family.Pipelines.Ensure(key, [&]() -> VkPipeline {
        const ShaderHandle vertex = MaterialVertexStage(family, *type, variant.DrawnInPart);
        if (!EnsureStage(family.Fragment, type->FragmentSpirv, type->Name) || !vertex.IsValid())
            return VK_NULL_HANDLE;
        return BuildNamed(*Pipelines, Device,
                          MakeShadedPipeline(vertex, family.Fragment, PipelineLayout, frame,
                                             static_cast<std::size_t>(pipelineId), variant, layer),
                          type->Name.c_str());
    });
    if (pipeline == VK_NULL_HANDLE)
    {
        family.Failed = true;
        if (Log != nullptr)
            Log->Error("Material shader '{}' did not build; its materials draw with the built-in shading",
                       type->Name);
    }
    return pipeline;
}

void MeshForwardPass::BuildNewMaterialShaders(const FrameContext& frame, const MaterialCache& materials)
{
    if (ActiveDebugView != RenderDebugView::None)
        return;
    const MaterialShadersBuilt wanted{ materials.Arrivals(), frame.AttachmentFormats(), ViewVariant.Reflections };
    if (ActiveOutlineSlot != 0 || BuiltFor == wanted)
        return;
    materials.ForEach([&](const Material& material) {
        const MaterialShaderType* const type = materials.Shaders().Get(material.Shader);
        // One that reads the mirrored image takes another pipeline in the frames that draw that image.
        if (type != nullptr && !type->Reads.Mirrored)
            (void)MaterialShaderPipeline(frame, materials.Shaders(), material.Shader, SelectOpaquePipeline(material),
                                         ViewVariant, LayerOf(ResolveMaterialPass(material)));
    });
    BuiltFor = wanted;
}

VkPipeline MeshForwardPass::SecondStagePipeline(const FrameContext& frame, SecondStage& stage,
                                                const SecondStageSource& source, const RenderQueueItem& item)
{
    if (stage.Failed)
        return VK_NULL_HANDLE;
    const MeshDrawVariant variant{ .DrawnInPart = VariantOf(item).DrawnInPart, .Reflections = ReflectionSource::Rooms };
    const MaterialPipelineKey key{ frame.AttachmentFormats(), source.Layer, variant.DrawnInPart, variant.Reflections,
                                   item.Pipeline };
    const VkPipeline pipeline = stage.Pipelines.Ensure(key, [&]() -> VkPipeline {
        if (!EnsureStage(stage.Fragment, source.FragmentSpirv, source.Name) || !source.Vertex.IsValid())
            return VK_NULL_HANDLE;
        GraphicsPipelineDesc desc = MakeShadedPipeline(source.Vertex, stage.Fragment, PipelineLayout, frame,
                                                       static_cast<std::size_t>(item.Pipeline), variant, source.Layer);
        source.AdjustState(desc);
        return BuildNamed(*Pipelines, Device, desc, std::string(source.Name).c_str());
    });
    if (pipeline == VK_NULL_HANDLE)
    {
        stage.Failed = true;
        if (Log != nullptr)
            Log->Error("A second stage of '{}' did not build; {}", source.Name, source.FailureConsequence);
    }
    return pipeline;
}

VkPipeline MeshForwardPass::MirroredPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                             const Material& material, const RenderQueueItem& item)
{
    MaterialShaderFamily* const family = MaterialFamilyOf(shaders, material.Shader);
    if (family == nullptr)
        return VK_NULL_HANDLE;
    const MaterialShaderType& type = *shaders.Get(material.Shader);
    return SecondStagePipeline(frame, family->Mirrored,
                               { .Name = type.Name,
                                 .FragmentSpirv = type.MirroredFragmentSpirv,
                                 .Vertex = MaterialVertexStage(*family, type, VariantOf(item).DrawnInPart),
                                 .Layer = MeshLayer::Blended,
                                 .AdjustState = CoverWithoutDepth,
                                 .FailureConsequence = "its surfaces mirror nothing but the ambient light" },
                               item);
}

VkPipeline MeshForwardPass::PolishedPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                             const Material& material, const RenderQueueItem& item)
{
    const std::size_t inPart = VariantOf(item).DrawnInPart;
    SecondStageSource source{ .Name = "Forward/Polished",
                              .FragmentSpirv = { kMeshPolishedFragSpv, kMeshPolishedFragSpvWordCount },
                              .Vertex = ShaderSets[inPart].Vertex,
                              .Layer = MeshLayer::Opaque,
                              .AdjustState = AddToUncoveredSurface,
                              .FailureConsequence = "its surfaces mirror only the pictures of their rooms" };
    MaterialShaderFamily* const family = MaterialFamilyOf(shaders, material.Shader);
    if (family == nullptr)
        return SecondStagePipeline(frame, BuiltInPolished, source, item);
    const MaterialShaderType& type = *shaders.Get(material.Shader);
    source.Name = type.Name;
    source.FragmentSpirv = type.PolishedFragmentSpirv;
    source.Vertex = MaterialVertexStage(*family, type, inPart);
    return SecondStagePipeline(frame, family->Polished, source, item);
}

ShaderHandle MeshForwardPass::MaterialVertexStage(MaterialShaderFamily& family, const MaterialShaderType& type,
                                                  std::size_t inPart)
{
    if (type.VertexSpirv.empty())
        return ShaderSets[inPart].Vertex;
    const bool clips = inPart == 1 && ClipMethod == MeshClipMethod::ClipDistance;
    ShaderHandle& vertex = family.Vertex[inPart];
    (void)EnsureStage(vertex, clips ? type.VertexClipDistanceSpirv : type.VertexSpirv, type.Name);
    return vertex;
}

bool MeshForwardPass::EnsureStage(ShaderHandle& stage, std::span<const std::uint32_t> spirv,
                                  std::string_view name) const
{
    if (!stage.IsValid())
        stage = Shaders->CreateModuleFromSpirv(spirv.data(), static_cast<uint32_t>(spirv.size()),
                                               std::string(name).c_str());
    return stage.IsValid();
}

void MeshForwardPass::ReleaseMaterialShaderFamilies()
{
    for (const MaterialShaderFamily& family : MaterialShaderFamilies)
    {
        Shaders->Destroy(family.Fragment);
        Shaders->Destroy(family.Mirrored.Fragment);
        Shaders->Destroy(family.Polished.Fragment);
        for (const ShaderHandle vertex : family.Vertex)
            Shaders->Destroy(vertex);
    }
    MaterialShaderFamilies.clear();
    BuiltFor = {};
}

std::optional<MeshForwardPass::ItemGeometry> MeshForwardPass::GeometryOf(const DrawContext& ctx,
                                                                         const RenderQueueItem& item) const
{
    if (item.Mark.has_value())
    {
        if (Marks == nullptr || !Marks->IsValid())
            return std::nullopt;
        return ItemGeometry{ .Vertices = Marks->Vertices(),
                             .Indices = Marks->Indices(),
                             .IndexOffset = DecalMarkBuffers::FirstIndexOf(item.Mark->Slot),
                             .IndexCount = item.Mark->IndexCount };
    }
    const GpuStaticMesh* mesh = item.SkinnedMesh.IsValid()
        ? (ctx.SkinnedMeshes != nullptr ? ctx.SkinnedMeshes->Get(item.SkinnedMesh) : nullptr)
        : ctx.Meshes.Get(item.Mesh);
    if (mesh == nullptr || item.SectionIndex >= mesh->Sections.size())
        return std::nullopt;
    const StaticMeshSection& section = mesh->Sections[item.SectionIndex];
    const BufferHandle posed = Poses != nullptr ? Poses->PosedVerticesOf(item.PoseSlot) : BufferHandle{};
    return ItemGeometry{ .Vertices = posed.IsValid() ? posed : mesh->VertexBuffer,
                         .Indices = mesh->IndexBuffer,
                         .IndexOffset = section.IndexOffset,
                         .IndexCount = section.IndexCount };
}

void MeshForwardPass::RecordItem(const FrameContext& frame, const DrawContext& ctx, const RenderQueueItem& item,
                                 MeshLayer layer, uint32_t firstInstance, uint32_t instanceCount)
{
    const Material* material = ctx.Materials.Get(item.Material);
    if (material == nullptr)
        return;
    const VkPipeline pipeline = SelectPipeline(frame, ctx.Materials.Shaders(), *material, item, layer);
    SubmitItem(frame, ctx, item, *material, pipeline, firstInstance, instanceCount);
}

void MeshForwardPass::SubmitItem(const FrameContext& frame, const DrawContext& ctx, const RenderQueueItem& item,
                                 const Material& material, VkPipeline pipeline, uint32_t firstInstance,
                                 uint32_t instanceCount)
{
    const std::optional<ItemGeometry> geometry = GeometryOf(ctx, item);
    if (!geometry.has_value() || pipeline == VK_NULL_HANDLE)
        return;

    // Layout-scoped, so independent of whatever the submitter decides to rebind.
    const MeshPushConstants push = MakePushConstants(material, item, ctx.BaseColorScale, ctx.Materials);
    vkCmdPushConstants(frame.Cmd, PipelineLayout, kPushStages, 0, sizeof(push), &push);
    ++Stats.MaterialSwitches;

    MeshDrawCommand draw{};
    draw.Pipeline = pipeline;
    draw.VertexBuffer = Buffers->GetBuffer(geometry->Vertices);
    draw.IndexBuffer = Buffers->GetBuffer(geometry->Indices);
    draw.IndexCount = geometry->IndexCount;
    draw.IndexOffset = geometry->IndexOffset;
    draw.InstanceCount = instanceCount;
    draw.FirstInstance = firstInstance;
    Submitter.Submit(frame.Cmd, draw);
}

void MeshForwardPass::DrawOutlineMask(const FrameContext& frame, const CameraRenderData& camera,
                                      StaticMeshCache& meshes, MaterialCache& materials,
                                      const SkinnedMeshCache* skinnedMeshes, OutlineFrame& outlines)
{
    // The mask shades nothing, so it reads no lights.
    static const RenderLightSet kNoLights{};
    for (const OutlineStyleId style : outlines.DrawOrder)
    {
        const DrawContext queue{ .Camera = camera,
                                 .Lights = kNoLights,
                                 .Queue = outlines.Queues[style.Slot],
                                 .Meshes = meshes,
                                 .Materials = materials,
                                 .SkinnedMeshes = skinnedMeshes,
                                 .OutlineStyleSlot = style.Slot };
        Draw(frame, { &queue, 1 });
    }
}

void MeshForwardPass::Draw(const FrameContext& frame, std::span<const DrawContext> queues)
{
    DrawOpaqueThenDecals(frame, queues);
    for (const DrawContext& queue : queues)
        DrawBlended(frame, queue);
}

void MeshForwardPass::ForgetLastRecording()
{
    Stats = {};
    // Whatever recorded before this bound describes nothing now.
    Submitter.ClearTally();
    Submitter.Invalidate();
}

bool MeshForwardPass::BeginRecording(const FrameContext& frame)
{
    ForgetLastRecording();
    return PipelineLayout != VK_NULL_HANDLE && frame.DepthFormat != VK_FORMAT_UNDEFINED;
}

void MeshForwardPass::ActivateQueue(const DrawContext& ctx)
{
    ActiveOutlineSlot = ctx.OutlineStyleSlot;
    const bool showsDebugView = RenderDebugViewsAreBuilt() && ActiveOutlineSlot == 0;
    ActiveDebugView = showsDebugView ? ctx.Lights.DebugView : RenderDebugView::None;
}

uint32_t MeshForwardPass::BeginLayer(const FrameContext& frame, const DrawContext& ctx, MeshLayer layer,
                                     std::span<const RenderQueueItem> items, std::span<const uint32_t> order,
                                     std::optional<VkDeviceSize> viewUniforms)
{
    if (order.empty())
        return 0;
    const auto asked = static_cast<uint32_t>(order.size());
    const bool ready = viewUniforms.has_value() && EnsureFamilies(frame, ctx, layer);
    const uint32_t streamed = ready
        ? BindInstanceStream(frame, InstancesTag(layer), items, order.first(InstancesAllowed(layer, asked)))
        : 0;
    Stats.QueueItems += asked;
    CountUndrawn(layer, asked, streamed);
    if (streamed > 0)
        BindFrameState(frame, *viewUniforms);
    return streamed;
}

MeshForwardPass::DrawStats MeshForwardPass::FinishRecording()
{
    const MeshDrawTally& tally = Submitter.Tally();
    Stats.DrawCalls = tally.Draws;
    Stats.Triangles = tally.Triangles;
    Stats.PipelineSwitches = tally.PipelineBinds;
    return Stats;
}

void MeshForwardPass::DrawRuns(const FrameContext& frame, const DrawContext& ctx, const SortedMeshLayer& sorted,
                               uint32_t first, std::size_t count, std::optional<VkDeviceSize> viewUniforms)
{
    const uint32_t streamed =
        BeginLayer(frame, ctx, sorted.Layer, sorted.Items, sorted.Order.subspan(first, count), viewUniforms);
    if (streamed == 0)
        return;
    const auto endsBefore = [first](const RenderQueueRun& run) { return run.First + run.Count <= first; };
    const std::size_t end = first + streamed;
    for (auto run = std::ranges::partition_point(sorted.Runs, endsBefore);
         run != sorted.Runs.end() && run->First < end; ++run)
    {
        const RenderQueueRun drawn = PartOfRunWithin(*run, first, streamed);
        RecordItem(frame, ctx, sorted.Items[sorted.Order[drawn.First]], sorted.Layer, drawn.First - first, drawn.Count);
    }
}

void MeshForwardPass::DrawDecalsOf(const FrameContext& frame, std::span<const DrawContext> queues)
{
    DecalsByQueue.clear();
    for (const DrawContext& queue : queues)
        DecalsByQueue.push_back(queue.Queue.SortedDecals());
    OrderDecalsOfQueues(DecalsByQueue, DecalStretches, DecalsTaken);
    for (const DecalStretch& stretch : DecalStretches)
    {
        const DrawContext& queue = queues[stretch.Queue];
        if (!DrawsDecals(queue.Lights))
            continue;
        ActivateQueue(queue);
        DrawRuns(frame, queue, DecalsByQueue[stretch.Queue], stretch.First, stretch.Count,
                 ViewUniformsByQueue[stretch.Queue]);
    }
}

// Overdraw adds one fragment at a time, from black.
void MeshForwardPass::ClearForOverdraw(const FrameContext& frame, std::span<const DrawContext> queues) const
{
    const bool countsOverdraw = std::ranges::any_of(queues, [](const DrawContext& queue) {
        return queue.OutlineStyleSlot == 0 && queue.Lights.DebugView == RenderDebugView::Overdraw;
    });
    if (!countsOverdraw)
        return;

    VkClearAttachment clear{};
    clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    clear.colorAttachment = 0;

    VkClearRect rect{};
    rect.rect = ScissorOf(frame);
    rect.layerCount = 1;
    vkCmdClearAttachments(frame.Cmd, 1, &clear, 1, &rect);
}

MeshForwardPass::DrawStats MeshForwardPass::DrawOpaqueThenDecals(const FrameContext& frame,
                                                                 std::span<const DrawContext> queues)
{
    if (!BeginRecording(frame))
        return Stats;
    ClearForOverdraw(frame, queues);
    ViewUniformsByQueue.clear();
    RoomKeptForBlended = {};
    for (const DrawContext& queue : queues)
    {
        RoomKeptForBlended =
            CombinedNeed(RoomKeptForBlended,
                         BlendedScratchNeed(queue.Queue.Transparent().size(), Scratch->GetUniformAlignment()));
        ActivateQueue(queue);
        const bool drawsAny = !queue.Queue.Opaque().empty() || !queue.Queue.Decals().empty();
        ViewUniformsByQueue.push_back(drawsAny ? UploadViewUniforms(frame, queue, ViewUniformsTag()) : std::nullopt);
        const SortedMeshLayer opaque = queue.Queue.SortedOpaque();
        DrawRuns(frame, queue, opaque, 0, opaque.Order.size(), ViewUniformsByQueue.back());
        BuildNewMaterialShaders(frame, queue.Materials);
    }
    DrawDecalsOf(frame, queues);
    return FinishRecording();
}

MeshForwardPass::DrawStats MeshForwardPass::DrawBlended(const FrameContext& frame, const DrawContext& ctx)
{
    const std::vector<RenderQueueItem>& items = ctx.Queue.Transparent();
    if (!BeginRecording(frame) || items.empty())
        return Stats;

    // Back-to-front for this view. Per call rather than per frame: a host may
    // replay one queue under several cameras, and the order belongs to each.
    BuildTransparentOrder(items, ctx.Camera.Position, TransparentOrder, TransparentKeys);
    ActivateQueue(ctx);
    const uint32_t streamed = BeginLayer(frame, ctx, MeshLayer::Blended, items, TransparentOrder,
                                         UploadViewUniforms(frame, ctx, ViewUniformsTag()));

    // One draw per item, never merged: instances inside one draw have no order
    // against each other, and order is the contract.
    for (uint32_t position = 0; position < streamed; ++position)
        RecordItem(frame, ctx, items[TransparentOrder[position]], MeshLayer::Blended, position, 1);
    return FinishRecording();
}

MeshForwardPass::DrawStats MeshForwardPass::DrawMirrored(const FrameContext& frame, const DrawContext& ctx)
{
    const std::vector<RenderQueueItem>& items = ctx.Queue.Transparent();
    BuildTransparentOrder(items, ctx.Camera.Position, TransparentOrder, TransparentKeys);
    SecondStageOrder.clear();
    SecondStageRuns.clear();
    for (const uint32_t index : TransparentOrder)
    {
        if (!HasMirroredStage(ctx, items[index]))
            continue;
        SecondStageRuns.push_back({ .First = static_cast<uint32_t>(SecondStageOrder.size()), .Count = 1 });
        SecondStageOrder.push_back(index);
    }
    return DrawSecondStage(frame, ctx, items, &MeshForwardPass::MirroredPipeline);
}

MeshForwardPass::DrawStats MeshForwardPass::DrawPolished(const FrameContext& frame, const DrawContext& ctx)
{
    const SortedMeshLayer opaque = ctx.Queue.SortedOpaque();
    const bool readable = frame.SceneColorBindless != UINT32_MAX && frame.SceneDepthBindless != UINT32_MAX;
    const bool showsRooms = RoomReflectionFamily == OnDemandFamilyState::Ready;
    if (!readable || !showsRooms)
        return {};
    SecondStageOrder.clear();
    SecondStageRuns.clear();
    for (const RenderQueueRun& run : opaque.Runs)
    {
        const std::span<const uint32_t> drawn = opaque.Order.subspan(run.First, run.Count);
        const RenderQueueItem& first = opaque.Items[drawn.front()];
        if (!HasPolishedStage(first, ctx.Materials) || !CutsWithoutFragmentStage(first))
            continue;
        SecondStageRuns.push_back({ .First = static_cast<uint32_t>(SecondStageOrder.size()), .Count = run.Count });
        SecondStageOrder.insert(SecondStageOrder.end(), drawn.begin(), drawn.end());
    }
    return DrawSecondStage(frame, ctx, opaque.Items, &MeshForwardPass::PolishedPipeline);
}

MeshForwardPass::DrawStats MeshForwardPass::DrawSecondStage(const FrameContext& frame, const DrawContext& ctx,
                                                            std::span<const RenderQueueItem> items,
                                                            PipelineOfMaterial pipelineOf)
{
    ForgetLastRecording();
    if (PipelineLayout == VK_NULL_HANDLE || SecondStageOrder.empty())
        return Stats;

    if (!MirroredFits(Scratch->Room(), RoomKeptForBlended, SecondStageOrder.size(), Scratch->GetUniformAlignment()))
    {
        Scratch->CountPartialGrantAsFailure(ScratchTag::MirroredInstanceData);
        return Stats;
    }
    ActivateQueue(ctx);
    const auto viewUniforms = UploadViewUniforms(frame, ctx, ScratchTag::MirroredViewUniforms);
    if (!viewUniforms.has_value())
        return Stats;
    const uint32_t streamed = BindInstanceStream(frame, ScratchTag::MirroredInstanceData, items, SecondStageOrder);
    BindFrameState(frame, *viewUniforms);
    for (const RenderQueueRun& run : SecondStageRuns)
    {
        if (run.First + run.Count > streamed)
            break;
        const RenderQueueItem& item = items[SecondStageOrder[run.First]];
        const Material& material = *ctx.Materials.Get(item.Material);
        const VkPipeline pipeline = (this->*pipelineOf)(frame, ctx.Materials.Shaders(), material, item);
        SubmitItem(frame, ctx, item, material, pipeline, run.First, run.Count);
    }
    return FinishRecording();
}

SceneReads MeshForwardPass::BlendedReadsOfScene(const RenderQueue& queue, const MaterialCache& materials,
                                                const RenderLightSet& lights)
{
    if (DrawsDebugView(lights))
        return {};
    SceneReads reads;
    for (const RenderQueueItem& item : queue.Transparent())
    {
        const Material* material = materials.Get(item.Material);
        if (const MaterialShaderType* shader = material != nullptr ? materials.Shaders().Get(material->Shader) : nullptr)
            reads = reads | shader->Reads;
    }
    return reads;
}

SceneReads MeshForwardPass::PolishedReadsOfScene(const RenderQueue& queue, const MaterialCache& materials,
                                                 const RenderLightSet& lights)
{
    if (queue.MayBePolishedCount() == 0 || !lights.NeedsReflectionPipelines || DrawsDebugView(lights))
        return {};
    const bool any = std::ranges::any_of(
        queue.Opaque(), [&](const RenderQueueItem& item) { return HasPolishedStage(item, materials); });
    return { .Depth = any, .Color = any };
}

void MeshForwardPass::Teardown()
{
    if (Shaders != nullptr)
    {
        ReleaseMaterialShaderFamilies();
        for (std::size_t inPart = 0; inPart < kClipVariantCount; ++inPart)
            DestroyShaders(inPart);
        DestroyLightImageShaders();
        Shaders->Destroy(BuiltInPolished.Fragment);
    }
    BuiltInPolished = {};
    ShaderSets = {};
    LightImageShaderSets = {};
    DrawnInPartFamily = OnDemandFamilyState::NotBuilt;
    LightImageFamily = OnDemandFamilyState::NotBuilt;
    RoomReflectionFamily = OnDemandFamilyState::NotBuilt;
    ViewVariant = {};
    for (std::size_t inPart = 0; inPart < kClipVariantCount; ++inPart)
    {
        OutlineMaskPipelines[inPart].Reset();
        OverdrawPipelines[inPart].Reset();
        for (ByClip<kDebugPipelineCount>& family : DebugPipelines)
            family[inPart].Reset();
    }
    ShadedPipelines = {};
    ActiveDebugView = RenderDebugView::None;
    if (PipelineLayout != VK_NULL_HANDLE && Device != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
    PipelineLayout = VK_NULL_HANDLE;
    Bindings = nullptr;
    Device = VK_NULL_HANDLE;
}
