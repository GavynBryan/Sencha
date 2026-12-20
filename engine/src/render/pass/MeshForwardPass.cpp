#include <render/pass/MeshForwardPass.h>

#include <graphics/vulkan/DepthState.h>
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
#include <render/EyeRelativeViewProjection.h>
#include <shaders/kMeshForwardFragClipDiscardSpv.h>
#include <shaders/kMeshForwardFragLightImagesClipDiscardSpv.h>
#include <shaders/kMeshForwardFragLightImagesSpv.h>
#include <shaders/kMeshForwardFragSpv.h>
#include <shaders/kMeshForwardVertClipDiscardSpv.h>
#include <shaders/kMeshForwardVertClipDistanceSpv.h>
#include <shaders/kMeshForwardVertSpv.h>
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
    ShaderSpecializationConstant DrawnInPartConstant(std::size_t inPart)
    {
        return { .Id = 3, .Value = static_cast<std::uint32_t>(inPart) };
    }

    GraphicsPipelineDesc MakeShadedPipeline(ShaderHandle vertexShader, ShaderHandle fragmentShader,
                                            VkPipelineLayout layout, const FrameContext& frame,
                                            std::size_t variant, std::size_t inPart, bool blended)
    {
        const auto has = [variant](std::uint8_t bit) { return (variant & bit) != 0 ? 1u : 0u; };
        GraphicsPipelineDesc desc = MakeMeshPipelineBase(vertexShader, layout);
        desc.FragmentShader = fragmentShader;
        desc.DepthTest = true;
        desc.DepthWrite = !blended;
        desc.ColorBlend = { blended ? PremultipliedOver() : ColorBlendAttachmentDesc{} };
        desc.ColorFormats = { frame.TargetFormat };
        desc.DepthFormat = frame.DepthFormat;
        desc.StencilFormat = frame.StencilFormat;
        desc.FragmentSpecializationConstants = {
            ShaderSpecializationConstant{ .Id = 0, .Value = has(kOpaquePipelineUnlitBit) },
            ShaderSpecializationConstant{ .Id = 1, .Value = has(kOpaquePipelineMaskedBit) },
            ShaderSpecializationConstant{ .Id = 2, .Value = blended ? 1u : 0u },
            DrawnInPartConstant(inPart),
        };
        desc.CullMode = has(kOpaquePipelineDoubleSidedBit) != 0 ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
        return desc;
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

    MeshPushConstants MakePushConstants(const Material& material, const RenderQueueItem& item, Vec4 tint,
                                        const TargetTextureTable& targets)
    {
        MeshPushConstants push{};
        push.BaseColor = Vec4{ material.BaseColor.X * tint.X, material.BaseColor.Y * tint.Y,
                               material.BaseColor.Z * tint.Z, material.BaseColor.W * tint.W };
        push.EmissiveFactor = Vec4(material.EmissiveFactor.X, material.EmissiveFactor.Y,
                                   material.EmissiveFactor.Z, material.EmissiveStrength);
        push.NormalScale = material.NormalScale;
        push.RoughnessFactor = material.RoughnessFactor;
        push.MetallicFactor = material.MetallicFactor;
        push.SpecularIntensity = material.SpecularIntensity;
        // A slot naming a target samples what its writer published this frame.
        push.BaseColorTextureIndex = targets.Resolve(material.BaseColorTextureIndex);
        push.NormalTextureIndex = targets.Resolve(material.NormalTextureIndex);
        push.OrmTextureIndex = targets.Resolve(material.OrmTextureIndex);
        push.EmissiveTextureIndex = targets.Resolve(material.EmissiveTextureIndex);
        push.ReceiveShadows = material.ReceiveShadows ? 1u : 0u;
        push.LightmapTextureIndex = item.LightmapTextureIndex;
        push.AoTextureIndex = item.AoTextureIndex;
        push.AlphaCutoff = material.AlphaCutoff;
        push.Params = material.ShaderParams;
        push.OpeningCutMask = item.OpeningCutMask;
        return push;
    }
} // namespace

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
static_assert(sizeof(MeshPushConstants) == 116);

static_assert(offsetof(MeshInstanceData, World) == 0);
static_assert(offsetof(MeshInstanceData, LightmapScaleBias) == 64);
static_assert(sizeof(MeshInstanceData) == 80);

// The frame block's layout contract, in chained form: each field starts where
// the previous one ends, which is the std140 property the GLSL mirror relies on
// -- the compiler inserted no padding of its own, only the explicit pad
// members. Chained rather than absolute so that inserting a field (a cascade
// array is the expected one) renumbers nothing below it; the absolute anchors
// are the first field and the total size at the end, and only the size is a
// conscious edit on insertion.
static_assert(offsetof(MeshViewUniforms, EyeRelativeViewProjection) == 0);
static_assert(offsetof(MeshViewUniforms, ViewPositionTime)
              == offsetof(MeshViewUniforms, EyeRelativeViewProjection) + sizeof(Mat4));
static_assert(offsetof(MeshViewUniforms, AmbientSky)
              == offsetof(MeshViewUniforms, ViewPositionTime) + sizeof(Vec4));
static_assert(offsetof(MeshViewUniforms, AmbientGround)
              == offsetof(MeshViewUniforms, AmbientSky) + sizeof(Vec4));
static_assert(offsetof(MeshViewUniforms, DiffuseWrap)
              == offsetof(MeshViewUniforms, AmbientGround) + sizeof(Vec4));
static_assert(offsetof(MeshViewUniforms, LightCount)
              == offsetof(MeshViewUniforms, DiffuseWrap) + 4 * sizeof(float));
// LightCount, LightImageCount and two pads fill one 16-byte slot, so the light array lands
// aligned with no hidden pad.
static_assert(offsetof(MeshViewUniforms, Lights)
              == offsetof(MeshViewUniforms, LightCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, SpotShadowCount)
              == offsetof(MeshViewUniforms, Lights) + sizeof(GpuLight) * kMaxForwardLights);
// Count plus three more scalars (BakedAoEnabled and two pads) per section, so
// each array starts on the 16-byte boundary std140 gives its GLSL twin.
static_assert(offsetof(MeshViewUniforms, SpotShadows)
              == offsetof(MeshViewUniforms, SpotShadowCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, PointShadowCount)
              == offsetof(MeshViewUniforms, SpotShadows)
                     + sizeof(GpuSpotShadow) * kMaxSpotShadows);
static_assert(offsetof(MeshViewUniforms, PointShadows)
              == offsetof(MeshViewUniforms, PointShadowCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, ProbeVolumeCount)
              == offsetof(MeshViewUniforms, PointShadows)
                     + sizeof(GpuPointShadow) * kMaxPointShadows);
static_assert(offsetof(MeshViewUniforms, ProbeVolumes)
              == offsetof(MeshViewUniforms, ProbeVolumeCount) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, DebugView)
              == offsetof(MeshViewUniforms, ProbeVolumes)
                     + sizeof(GpuProbeVolume) * kMaxActiveProbeVolumes);
static_assert(offsetof(MeshViewUniforms, LightImageCount)
              == offsetof(MeshViewUniforms, LightCount) + sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, LightImages)
              == offsetof(MeshViewUniforms, DebugView) + 4 * sizeof(std::uint32_t));
static_assert(offsetof(MeshViewUniforms, OpeningCuts)
              == offsetof(MeshViewUniforms, LightImages) + sizeof(GpuLightImage) * kMaxLightImages);
static_assert(sizeof(MeshViewUniforms)
              == offsetof(MeshViewUniforms, OpeningCuts) + sizeof(OpeningCut) * kMaxOpeningCuts);
static_assert(offsetof(OpeningCut, Origin) == 0);
static_assert(offsetof(OpeningCut, NormalAndHalfThickness) == 16);
static_assert(offsetof(OpeningCut, RightAndHalfExtent) == 32);
static_assert(offsetof(OpeningCut, UpAndHalfExtent) == 48);
static_assert(offsetof(GpuLightImage, Light) == 0);
static_assert(offsetof(GpuLightImage, NormalDepth) == 64);
static_assert(offsetof(GpuLightImage, Across) == 80);
static_assert(offsetof(GpuLightImage, Up) == 96);
static_assert(sizeof(GpuSpotShadow) == 96);
static_assert(offsetof(GpuSpotShadow, ViewProjection) == 0);
static_assert(offsetof(GpuSpotShadow, AtlasScaleBias) == 64);
static_assert(offsetof(GpuSpotShadow, SamplingParams) == 80);
static_assert(sizeof(GpuPointShadow) == 32);
static_assert(offsetof(GpuPointShadow, PositionFar) == 0);
static_assert(offsetof(GpuPointShadow, Params) == 16);
static_assert(sizeof(MeshViewUniforms) == 7632);
static_assert(offsetof(GpuLight, PositionRange) == 0);
static_assert(offsetof(GpuLight, DirectionCone) == 16);
static_assert(offsetof(GpuLight, ColorIntensity) == 32);
static_assert(offsetof(GpuLight, Type) == 48);
static_assert(offsetof(GpuLight, ShadowIndex) == 52);
static_assert(offsetof(GpuLight, ConeScale) == 56);
static_assert(offsetof(GpuLight, ConeOffset) == 60);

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
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        .DebugFragment = Shaders->CreateModuleFromSpirv(kMeshDebugViewFragSpv, kMeshDebugViewFragSpvWordCount,
                                                        "Mesh debug-view fragment"),
#endif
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

    // Fragment only. The vertex stage carried a copy of the block for years
    // without reading a field of it, and the copy drifted -- stale names over
    // the right offsets. One mirror, one stage: a vertex-stage consumer must
    // widen this *and* the vkCmdPushConstants flags below together.
    VkPushConstantRange push{};
    push.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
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

    // Build the pipeline set now rather than inside the first Draw. Both
    // formats are already known here, and driver compilation of the four
    // variants costs tens of milliseconds: paid at load it is invisible, paid
    // on the first visible frame it is a hitch. A later format change still
    // falls back to the rebuild inside EnsurePipelines.
    if (PipelineLayout != VK_NULL_HANDLE && services.Swapchain != nullptr)
    {
        const FrameContext prewarm = SceneScopeFormats(services);
        if (prewarm.TargetFormat != VK_FORMAT_UNDEFINED
            && prewarm.DepthFormat != VK_FORMAT_UNDEFINED)
        {
            (void)EnsurePipelines(prewarm, 0, 0);
        }
    }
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
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        .DebugFragment = distance ? Shaders->CreateModuleFromSpirv(kMeshDebugViewFragSpv,
                                                                   kMeshDebugViewFragSpvWordCount,
                                                                   "Mesh debug-view fragment")
                                  : Shaders->CreateModuleFromSpirv(kMeshDebugViewFragClipDiscardSpv,
                                                                   kMeshDebugViewFragClipDiscardSpvWordCount,
                                                                   "Mesh debug-view fragment, clip discard"),
#endif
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
#ifdef SENCHA_ENABLE_RENDER_PROFILING
            .DebugFragment = discard
                ? Shaders->CreateModuleFromSpirv(kMeshDebugViewFragLightImagesClipDiscardSpv,
                                                 kMeshDebugViewFragLightImagesClipDiscardSpvWordCount,
                                                 "Mesh debug-view fragment, light images, clip discard")
                : Shaders->CreateModuleFromSpirv(kMeshDebugViewFragLightImagesSpv,
                                                 kMeshDebugViewFragLightImagesSpvWordCount,
                                                 "Mesh debug-view fragment, light images"),
#endif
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
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        Shaders->Destroy(set.DebugFragment);
#endif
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
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    Shaders->Destroy(set.DebugFragment);
#endif
    set = {};
}

bool MeshForwardPass::EnsurePipelines(const FrameContext& frame, std::size_t inPart, std::size_t images)
{
    static constexpr const char* kPipelineNames[kOpaquePipelineCount] = {
        "Forward/StandardLitBack",
        "Forward/StandardLitDoubleSided",
        "Forward/UnlitBack",
        "Forward/UnlitDoubleSided",
        "Forward/StandardLitBackMasked",
        "Forward/StandardLitDoubleSidedMasked",
        "Forward/UnlitBackMasked",
        "Forward/UnlitDoubleSidedMasked",
    };

    const ShaderHandle vertex = ShaderSets[inPart].Vertex;
    const ShaderHandle fragment = images != 0 ? LightImageShaderSets[inPart].Fragment : ShaderSets[inPart].Fragment;
    return OpaquePipelines[images][inPart].Ensure(
        frame.AttachmentFormats(),
        [&](std::size_t index) {
            return BuildNamed(*Pipelines, Device,
                              MakeShadedPipeline(vertex, fragment, PipelineLayout, frame, index, inPart, false),
                              kPipelineNames[index]);
        });
}

bool MeshForwardPass::EnsureTransparentPipelines(const FrameContext& frame, std::size_t inPart, std::size_t images)
{
    static constexpr const char* kTransparentNames[kTransparentPipelineCount] = {
        "Forward/TransparentLitBack",
        "Forward/TransparentLitDoubleSided",
        "Forward/TransparentUnlitBack",
        "Forward/TransparentUnlitDoubleSided",
    };

    const ShaderHandle vertex = ShaderSets[inPart].Vertex;
    const ShaderHandle fragment = images != 0 ? LightImageShaderSets[inPart].Fragment : ShaderSets[inPart].Fragment;
    return TransparentPipelines[images][inPart].Ensure(
        frame.AttachmentFormats(),
        [&](std::size_t index) {
            return BuildNamed(*Pipelines, Device,
                              MakeShadedPipeline(vertex, fragment, PipelineLayout, frame, index, inPart, true),
                              kTransparentNames[index]);
        });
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
            std::erase_if(desc.VertexAttributes, [](const auto& attribute) {
                return attribute.Location == 1 || attribute.Location >= 7;
            });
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
                DrawnInPartConstant(inPart),
            };
            desc.CullMode = doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
            return BuildNamed(*Pipelines, Device, desc, kNames[index]);
        });
}

#ifdef SENCHA_ENABLE_RENDER_PROFILING
bool MeshForwardPass::EnsureDebugPipelines(const FrameContext& frame, bool overdraw, std::size_t inPart,
                                           std::size_t images)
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
    const ShaderHandle fragment =
        images != 0 && !overdraw ? LightImageShaderSets[inPart].DebugFragment : ShaderSets[inPart].DebugFragment;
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
            DrawnInPartConstant(inPart),
        };
        return BuildNamed(*Pipelines, Device, desc, overdraw ? kOverdrawNames[index] : kDebugNames[index]);
    };

    const AttachmentFormatKey key = frame.AttachmentFormats();
    return overdraw ? OverdrawPipelines[inPart].Ensure(key, build)
                    : DebugPipelines[images][inPart].Ensure(key, build);
}
#endif

bool MeshForwardPass::EnsureVariant(const FrameContext& frame, std::size_t inPart, std::size_t images, bool transparent)
{
    if (ActiveOutlineSlot != 0)
        return EnsureOutlineMaskPipelines(frame, inPart);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    if (ActiveDebugView != RenderDebugView::None)
        return EnsureDebugPipelines(frame, ActiveDebugView == RenderDebugView::Overdraw, inPart, images);
#endif
    return EnsurePipelines(frame, inPart, images) && (!transparent || EnsureTransparentPipelines(frame, inPart, images));
}

void MeshForwardPass::RecordOnDemandBuild(OnDemandFamilyState& family, bool built, std::string_view failure) const
{
    family = built ? OnDemandFamilyState::Ready : OnDemandFamilyState::Failed;
    if (!built && Log != nullptr)
        Log->Error("{}", failure);
}

bool MeshForwardPass::EnsureFamilies(const FrameContext& frame, const DrawContext& ctx, bool wantTransparent)
{
    ActiveLightImages = 0;
    if (!EnsureVariant(frame, 0, 0, wantTransparent))
        return false;

    const bool drawnInPartMayDraw = ctx.Queue.HasItemsDrawnInPart() || ctx.Queue.LinksActive();
    // A straddling half may be transparent, so the warm-up builds both families.
    if (drawnInPartMayDraw && DrawnInPartFamily != OnDemandFamilyState::Failed)
        RecordOnDemandBuild(DrawnInPartFamily, EnsureDrawnInPartShaders() && EnsureVariant(frame, 1, 0, true),
                            "The pipelines for meshes drawn in part did not build; halves of meshes straddling links draw "
                            "whole, and so do the walls links' openings lie on");

    const std::size_t images = LightImageVariantOf(ctx.Lights);
    if ((images == 0 && !ctx.Lights.LinksCarryLight) || LightImageFamily == OnDemandFamilyState::Failed)
        return true;
    const bool built = EnsureLightImageShaders() && EnsureVariant(frame, 0, 1, true)
                    && (DrawnInPartFamily != OnDemandFamilyState::Ready || EnsureVariant(frame, 1, 1, true));
    RecordOnDemandBuild(LightImageFamily, built,
                        "The light image pipelines did not build; light carried through links is not drawn");
    ActiveLightImages = built ? images : 0u;
    return true;
}

std::optional<VkDeviceSize> MeshForwardPass::UploadViewUniforms(
    const CameraRenderData& camera, const RenderLightSet& lights, std::span<const OpeningCut> cuts)
{
    MeshViewUniforms uniforms{};
    const EyeRelativeView eyeView = MakeEyeRelativeViewProjection(camera);
    uniforms.EyeRelativeViewProjection = eyeView.Matrix;
    uniforms.ViewPositionTime = eyeView.Eye;
    uniforms.ViewPositionTime.W = static_cast<float>(camera.TimeSeconds);
    uniforms.AmbientSky = Vec4(lights.AmbientSky.X, lights.AmbientSky.Y, lights.AmbientSky.Z, 0.0f);
    uniforms.AmbientGround = Vec4(lights.AmbientGround.X, lights.AmbientGround.Y, lights.AmbientGround.Z, 0.0f);
    uniforms.DiffuseWrap = lights.DiffuseWrap;
    uniforms.MinAmbient = lights.MinAmbient;
    uniforms.ShadowDarkness = lights.ShadowDarkness;
    uniforms.BakedDirectEnabled = lights.BakedDirectEnabled ? 1u : 0u;
    uniforms.BakedAoEnabled = lights.BakedAoEnabled ? 1u : 0u;

    const std::uint32_t lightCount =
        lights.Count < kMaxForwardLights ? lights.Count : kMaxForwardLights;
    uniforms.LightCount = lightCount;
    std::memcpy(uniforms.Lights, lights.Lights, sizeof(GpuLight) * lightCount);

    const std::uint32_t shadowCount =
        lights.SpotShadowCount < kMaxSpotShadows
            ? lights.SpotShadowCount
            : kMaxSpotShadows;
    uniforms.SpotShadowCount = shadowCount;
    for (std::uint32_t index = 0; index < shadowCount; ++index)
    {
        uniforms.SpotShadows[index].ViewProjection =
            lights.SpotShadows[index].ViewProjection.Transposed();
        uniforms.SpotShadows[index].AtlasScaleBias =
            lights.SpotShadows[index].AtlasScaleBias;
        uniforms.SpotShadows[index].SamplingParams =
            lights.SpotShadows[index].SamplingParams;
    }

    const std::uint32_t pointShadowCount =
        lights.PointShadowCount < kMaxPointShadows
            ? lights.PointShadowCount
            : kMaxPointShadows;
    uniforms.PointShadowCount = pointShadowCount;
    for (std::uint32_t index = 0; index < pointShadowCount; ++index)
    {
        uniforms.PointShadows[index].PositionFar =
            lights.PointShadows[index].PositionFar;
        uniforms.PointShadows[index].Params =
            lights.PointShadows[index].Params;
    }

    const std::uint32_t probeVolumeCount =
        lights.ProbeVolumeCount < kMaxActiveProbeVolumes
            ? lights.ProbeVolumeCount
            : kMaxActiveProbeVolumes;
    uniforms.ProbeVolumeCount = probeVolumeCount;
    std::memcpy(uniforms.ProbeVolumes, lights.ProbeVolumes,
                sizeof(GpuProbeVolume) * probeVolumeCount);

    const std::uint32_t imageCount = std::min(lights.LightImageCount, kMaxLightImages);
    uniforms.LightImageCount = imageCount;
    std::memcpy(uniforms.LightImages, lights.LightImages, sizeof(GpuLightImage) * imageCount);

#ifdef SENCHA_ENABLE_RENDER_PROFILING
    uniforms.DebugView = static_cast<std::uint32_t>(ActiveDebugView);
#endif
    uniforms.OutlineStyleSlot = ActiveOutlineSlot;

    auto allocation = Scratch->AllocateUniform(sizeof(MeshViewUniforms),
                                               ActiveOutlineSlot != 0 ? ScratchTag::OutlineViewUniforms
                                                                      : ScratchTag::ForwardViewUniforms);
    if (!allocation.IsValid())
        return std::nullopt;
    std::memcpy(allocation.Mapped, &uniforms,
                offsetof(MeshViewUniforms, LightImages) + sizeof(GpuLightImage) * imageCount);
    if (!cuts.empty())
        std::memcpy(static_cast<std::byte*>(allocation.Mapped) + offsetof(MeshViewUniforms, OpeningCuts), cuts.data(),
                    cuts.size_bytes());
    return allocation.Offset;
}

uint32_t MeshForwardPass::BindInstanceStream(const FrameContext& frame,
                                             const RenderQueue& queue)
{
    const std::vector<RenderQueueItem>& items = queue.Opaque();
    const std::vector<uint32_t>& order = queue.OpaqueOrder();
    const std::vector<RenderQueueItem>& transparent = queue.Transparent();

    // A short grant is a prefix of the draw order, not a gap in it: draws
    // index instances by queue position, and every run left over would need
    // slice space that the short grant just proved is gone. Transparent
    // instances sit at the tail, after every opaque one, so they are also the
    // first to be clipped -- effects drop before world geometry does.
    auto stream = Scratch->AllocateVertexElements(
        static_cast<uint32_t>(order.size() + TransparentOrder.size()),
        sizeof(MeshInstanceData),
        ActiveOutlineSlot != 0 ? ScratchTag::OutlineInstanceData : ScratchTag::ForwardInstanceData);
    if (!stream.IsValid())
        return 0;

    const uint32_t opaqueCount =
        std::min(stream.Count, static_cast<uint32_t>(order.size()));
    MeshInstanceData* instances = static_cast<MeshInstanceData*>(stream.Grant.Mapped);
    for (uint32_t i = 0; i < opaqueCount; ++i)
    {
        const RenderQueueItem& item = items[order[i]];
        instances[i].World = InstanceWorldWithClipPlane(item.WorldMatrix, DrawnClipPlane(item)).Transposed();
        instances[i].LightmapScaleBias = item.LightmapScaleBias;
    }
    for (uint32_t i = opaqueCount; i < stream.Count; ++i)
    {
        const RenderQueueItem& item =
            transparent[TransparentOrder[i - opaqueCount]];
        instances[i].World = InstanceWorldWithClipPlane(item.WorldMatrix, DrawnClipPlane(item)).Transposed();
        instances[i].LightmapScaleBias = item.LightmapScaleBias;
    }

    VkBuffer instanceBuffer = Buffers->GetBuffer(stream.Grant.Buffer);
    vkCmdBindVertexBuffers(frame.Cmd, 1, 1, &instanceBuffer, &stream.Grant.Offset);
    return stream.Count;
}

void MeshForwardPass::PublishDropped(uint32_t instances, bool skipped) const
{
    if (Health == nullptr)
        return;
    Health->InstancesDropped += instances;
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

namespace
{
// A posed skinned item draws from the buffer the pre-skin dispatch wrote;
// everything else (and a skinned item whose pose was not produced this
// frame) draws its resident vertices. The posed buffer holds the same
// StaticMeshVertex layout at the same stride, so nothing else changes.
BufferHandle ResolveVertexBuffer(const RenderQueueItem& item,
                                 const GpuStaticMesh& mesh,
                                 const SkinnedPoseFrameData* poses)
{
    if (poses != nullptr && item.PoseSlot != UINT32_MAX
        && item.PoseSlot < poses->PosedBuffers.size()
        && poses->PosedBuffers[item.PoseSlot].IsValid())
    {
        return poses->PosedBuffers[item.PoseSlot];
    }
    return mesh.VertexBuffer;
}
} // namespace

// Outline and debug views show the surface, so they ignore blending and material shaders.
VkPipeline MeshForwardPass::SelectPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                           const Material& material, const RenderQueueItem& item, bool blended)
{
    const std::size_t inPart = DrawnInPartVariant(item);
    if (ActiveOutlineSlot != 0)
        return OutlineMaskPipelines[inPart].Get(DebugPipelineIndex(item.Pipeline));
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    if (ActiveDebugView != RenderDebugView::None)
        return (ActiveDebugView == RenderDebugView::Overdraw ? OverdrawPipelines[inPart]
                                                             : DebugPipelines[ActiveLightImages][inPart])
            .Get(DebugPipelineIndex(item.Pipeline));
#endif
    const bool materialShaderCanDraw = !DrawnClipPlane(item) || ClipMethod == MeshClipMethod::ClipDistance;
    if (material.Shader.IsValid() && materialShaderCanDraw)
        if (const VkPipeline custom = MaterialShaderPipeline(frame, shaders, material.Shader, item, blended);
            custom != VK_NULL_HANDLE)
            return custom;
    return blended ? TransparentPipelines[ActiveLightImages][inPart].Get(TransparentPipelineIndex(item.Pipeline))
                   : OpaquePipelines[ActiveLightImages][inPart].Get(static_cast<std::size_t>(item.Pipeline));
}

VkPipeline MeshForwardPass::MaterialShaderPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                                   MaterialShaderId id, const RenderQueueItem& item, bool blended)
{
    if (shaders.Stamp() != MaterialShaderStamp)
    {
        ReleaseMaterialShaderFamilies();
        MaterialShaderStamp = shaders.Stamp();
    }
    const MaterialShaderType* type = shaders.Get(id);
    if (type == nullptr)
        return VK_NULL_HANDLE;
    if (MaterialShaderFamilies.size() < shaders.Count())
        MaterialShaderFamilies.resize(shaders.Count());

    MaterialShaderFamily& family = MaterialShaderFamilies[id.Value - 1];
    if (family.Failed)
        return VK_NULL_HANDLE;
    if (!family.Fragment.IsValid())
        family.Fragment = Shaders->CreateModuleFromSpirv(
            type->FragmentSpirv.data(), static_cast<uint32_t>(type->FragmentSpirv.size()), type->Name.c_str());

    const std::size_t inPart = DrawnInPartVariant(item);
    const auto build = [&](std::size_t index) {
        return BuildNamed(*Pipelines, Device,
                          MakeShadedPipeline(ShaderSets[inPart].Vertex, family.Fragment, PipelineLayout, frame, index, inPart,
                                             blended),
                          type->Name.c_str());
    };
    const AttachmentFormatKey formats = frame.AttachmentFormats();
    const bool built = family.Fragment.IsValid() && ShaderSets[inPart].Vertex.IsValid()
        && (blended ? family.Transparent[inPart].Ensure(formats, build) : family.Opaque[inPart].Ensure(formats, build));
    if (!built)
    {
        family.Failed = true;
        if (Log != nullptr)
            Log->Error("Material shader '{}' did not build; its materials draw with the built-in shading",
                       type->Name);
        return VK_NULL_HANDLE;
    }
    return blended ? family.Transparent[inPart].Get(TransparentPipelineIndex(item.Pipeline))
                   : family.Opaque[inPart].Get(static_cast<std::size_t>(item.Pipeline));
}

void MeshForwardPass::ReleaseMaterialShaderFamilies()
{
    for (const MaterialShaderFamily& family : MaterialShaderFamilies)
        Shaders->Destroy(family.Fragment);
    MaterialShaderFamilies.clear();
}

void MeshForwardPass::RecordItem(const FrameContext& frame, const DrawContext& ctx, const RenderQueueItem& item,
                                 bool blended, uint32_t firstInstance, uint32_t instanceCount)
{
    const GpuStaticMesh* mesh = item.SkinnedMesh.IsValid()
        ? (ctx.SkinnedMeshes != nullptr ? ctx.SkinnedMeshes->Get(item.SkinnedMesh) : nullptr)
        : ctx.Meshes.Get(item.Mesh);
    const Material* material = ctx.Materials.Get(item.Material);
    if (mesh == nullptr || material == nullptr || item.SectionIndex >= mesh->Sections.size())
        return;
    const VkPipeline pipeline = SelectPipeline(frame, ctx.Materials.Shaders(), *material, item, blended);
    if (pipeline == VK_NULL_HANDLE)
        return;

    // Layout-scoped, so independent of whatever the submitter decides to rebind.
    const MeshPushConstants push = MakePushConstants(*material, item, ctx.Tint, ctx.Materials.TargetTextures());
    vkCmdPushConstants(frame.Cmd, PipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    ++LastStats.MaterialSwitches;

    const StaticMeshSection& section = mesh->Sections[item.SectionIndex];
    MeshDrawCommand draw{};
    draw.Pipeline = pipeline;
    draw.VertexBuffer = Buffers->GetBuffer(ResolveVertexBuffer(item, *mesh, Poses));
    draw.IndexBuffer = Buffers->GetBuffer(mesh->IndexBuffer);
    draw.IndexCount = section.IndexCount;
    draw.IndexOffset = section.IndexOffset;
    draw.InstanceCount = instanceCount;
    draw.FirstInstance = firstInstance;
    Submitter.Submit(frame.Cmd, draw);
}

void MeshForwardPass::PublishTally()
{
    const MeshDrawTally& tally = Submitter.Tally();
    LastStats.DrawCalls = tally.Draws;
    LastStats.Triangles = tally.Triangles;
    LastStats.PipelineSwitches = tally.PipelineBinds;
}

void MeshForwardPass::DrawRuns(const FrameContext& frame, const DrawContext& ctx,
                               uint32_t streamedInstances)
{
    const std::vector<RenderQueueItem>& items = ctx.Queue.Opaque();
    const std::vector<uint32_t>& order = ctx.Queue.OpaqueOrder();

    // BindFrameState and the instance stream have just been bound, so nothing
    // this submitter recorded on an earlier frame still describes the buffer.
    Submitter.ClearTally();
    Submitter.Invalidate();

    for (const RenderQueueRun& run : ctx.Queue.OpaqueRuns())
    {
        if (run.First >= streamedInstances)
            continue;
        RecordItem(frame, ctx, items[order[run.First]], false, run.First,
                   std::min(run.Count, streamedInstances - run.First));
    }
    PublishTally();
}

void MeshForwardPass::RecordTransparentItems(const FrameContext& frame,
                                             const DrawContext& ctx,
                                             uint32_t streamedInstances)
{
    const std::vector<RenderQueueItem>& items = ctx.Queue.Transparent();
    const uint32_t opaqueCount = static_cast<uint32_t>(ctx.Queue.OpaqueOrder().size());

    for (uint32_t position = 0; position < TransparentOrder.size(); ++position)
    {
        // Past the streamed grant there is no instance data to read.
        const uint32_t instanceIndex = opaqueCount + position;
        if (instanceIndex >= streamedInstances)
            break;
        RecordItem(frame, ctx, items[TransparentOrder[position]], true, instanceIndex, 1);
    }
    PublishTally();
}

void MeshForwardPass::DrawOutlineMask(const FrameContext& frame, const CameraRenderData& camera,
                                      StaticMeshCache& meshes, MaterialCache& materials,
                                      const SkinnedMeshCache* skinnedMeshes, OutlineFrame& outlines)
{
    // The mask shades nothing, so it reads no lights.
    static const RenderLightSet kNoLights{};
    for (const OutlineStyleId style : outlines.DrawOrder)
        Draw(frame, DrawContext{ .Camera = camera,
                                 .Lights = kNoLights,
                                 .Queue = outlines.Queues[style.Slot],
                                 .Meshes = meshes,
                                 .Materials = materials,
                                 .SkinnedMeshes = skinnedMeshes,
                                 .OutlineStyleSlot = style.Slot });
}

void MeshForwardPass::Draw(const FrameContext& frame, const DrawContext& ctx)
{
    const DrawToken token = DrawOpaque(frame, ctx);
    DrawTransparent(frame, ctx, token);
}

MeshForwardPass::DrawToken MeshForwardPass::DrawOpaque(const FrameContext& frame,
                                                       const DrawContext& ctx)
{
    const CameraRenderData& camera = ctx.Camera;
    const RenderLightSet& lights = ctx.Lights;
    const RenderQueue& queue = ctx.Queue;
    LastStats = DrawStats{
        .QueueItems = static_cast<uint32_t>(queue.OpaqueOrder().size()
                                            + queue.Transparent().size()),
    };

    if (PipelineLayout == VK_NULL_HANDLE || frame.DepthFormat == VK_FORMAT_UNDEFINED)
        return DrawToken{};
    if (queue.OpaqueOrder().empty() && queue.Transparent().empty())
        return DrawToken{};

    // Back-to-front for this view. Per call rather than per frame: a host may
    // replay one queue under several cameras, and the order belongs to each.
    BuildTransparentOrder(queue.Transparent(), camera.Position, TransparentOrder, TransparentKeys);

    // Past this point the pass has work, so every early return is a frame
    // that renders none of it.
    const auto giveUp = [this]
    {
        LastStats.Skipped = true;
        LastStats.InstancesDropped = LastStats.QueueItems;
        PublishDropped(LastStats.QueueItems, true);
        return DrawToken{};
    };
    // The transparent family only has to exist when something blends.
    const bool wantTransparent = !TransparentOrder.empty();
    ActiveOutlineSlot = ctx.OutlineStyleSlot;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    ActiveDebugView = ActiveOutlineSlot != 0 ? RenderDebugView::None : lights.DebugView;
#endif
    if (!EnsureFamilies(frame, ctx, wantTransparent))
        return giveUp();

    const std::optional<VkDeviceSize> uniformOffset = UploadViewUniforms(camera, lights, queue.OpeningCuts());
    if (!uniformOffset.has_value())
        return giveUp();
    const uint32_t streamed = BindInstanceStream(frame, queue);
    if (streamed == 0)
        return giveUp();
    // Whatever the slice could not carry goes unrendered this frame, and is
    // counted rather than silently missing from the image.
    LastStats.InstancesDropped = LastStats.QueueItems - streamed;
    PublishDropped(LastStats.InstancesDropped, false);

    BindFrameState(frame, *uniformOffset);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    if (ActiveDebugView == RenderDebugView::Overdraw)
    {
        VkClearAttachment clear{};
        clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        clear.colorAttachment = 0;

        VkClearRect rect{};
        rect.rect = ScissorOf(frame);
        rect.layerCount = 1;
        vkCmdClearAttachments(frame.Cmd, 1, &clear, 1, &rect);
    }
#endif
    DrawRuns(frame, ctx, streamed);
    return DrawToken{ .Valid = true, .StreamedInstances = streamed };
}

void MeshForwardPass::DrawTransparent(const FrameContext& frame,
                                      const DrawContext& ctx,
                                      const DrawToken& token)
{
    if (!token.Valid || TransparentOrder.empty())
        return;

    // The frame state and instance stream the opaque half bound are still
    // current; only the pipeline changes, and the submitter handles that.
    RecordTransparentItems(frame, ctx, token.StreamedInstances);
}

void MeshForwardPass::Teardown()
{
    if (Shaders != nullptr)
    {
        ReleaseMaterialShaderFamilies();
        for (std::size_t inPart = 0; inPart < kClipVariantCount; ++inPart)
            DestroyShaders(inPart);
        DestroyLightImageShaders();
    }
    ShaderSets = {};
    LightImageShaderSets = {};
    DrawnInPartFamily = OnDemandFamilyState::NotBuilt;
    LightImageFamily = OnDemandFamilyState::NotBuilt;
    ActiveLightImages = 0;
    for (std::size_t inPart = 0; inPart < kClipVariantCount; ++inPart)
    {
        OutlineMaskPipelines[inPart].Reset();
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        OverdrawPipelines[inPart].Reset();
#endif
        for (std::size_t images = 0; images < kLightImageVariantCount; ++images)
        {
            OpaquePipelines[images][inPart].Reset();
            TransparentPipelines[images][inPart].Reset();
#ifdef SENCHA_ENABLE_RENDER_PROFILING
            DebugPipelines[images][inPart].Reset();
#endif
        }
    }
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    ActiveDebugView = RenderDebugView::None;
#endif
    if (PipelineLayout != VK_NULL_HANDLE && Device != VK_NULL_HANDLE)
        vkDestroyPipelineLayout(Device, PipelineLayout, nullptr);
    PipelineLayout = VK_NULL_HANDLE;
    Bindings = nullptr;
    Device = VK_NULL_HANDLE;
}
