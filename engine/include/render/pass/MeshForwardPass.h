#pragma once

class DecalMarkBuffers;
struct GraphicsPipelineDesc;
struct RenderFrameHealth;

#include <graphics/FrameScratchRing.h>
#include <graphics/vulkan/MeshDrawSubmitter.h>
#include <graphics/vulkan/OnDemandPipelines.h>
#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <render/outline/OutlineFrame.h>
#include <render/extract/Camera.h>
#include <render/pass/LightBindings.h>
#include <graphics/vulkan/MeshViewUpload.h>
#include <graphics/vulkan/MeshClip.h>
#include <render/FluidRippleMap.h>
#include <render/MaterialCache.h>
#include <render/MeshInstanceData.h>
#include <render/MeshPushConstants.h>
#include <render/OpeningCut.h>
#include <render/RenderLight.h>
#include <render/RenderQueue.h>
#include <render/SkinnedPoseFrameData.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <render/static_mesh/StaticMeshCache.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The families drawn over the opaque one, decal and blended, vary over its low two axes -- bit 0
// double-sided, bit 1 unlit -- and never the mask bit, since the alpha modes
// are exclusive. Folding an opaque id keeps the classifier in one place.
inline constexpr std::size_t kOverOpaquePipelineCount = 4;

[[nodiscard]] constexpr std::size_t OverOpaquePipelineIndex(OpaquePipelineId id)
{
    return static_cast<std::size_t>(static_cast<std::uint8_t>(id)
                                    & (kOpaquePipelineDoubleSidedBit | kOpaquePipelineUnlitBit));
}

// The lit and debug families come without and with the light image loop, by whether the view
// draws images, so a view without them runs the shader it ran before images existed.
inline constexpr std::size_t kLightImageVariantCount = 2;

[[nodiscard]] constexpr std::size_t LightImageVariantOf(const RenderLightSet& lights)
{
    return lights.LightImageCount > 0 ? 1u : 0u;
}

// Building the family takes long enough to freeze a frame, so it is built once an image may appear.
[[nodiscard]] constexpr bool NeedsLightImageFamily(const RenderLightSet& lights)
{
    return lights.LightImageCount > 0 || lights.LightImagesMayAppear;
}

// The debug and overdraw families vary over two of the opaque family's three
// axes: cull mode and alpha masking. Bit 0 double-sided, bit 1 masked.
inline constexpr std::size_t kDebugPipelineCount = 4;

// Folds an opaque pipeline id onto the debug families' narrower axes.
[[nodiscard]] constexpr std::size_t DebugPipelineIndex(OpaquePipelineId id)
{
    const auto bits = static_cast<std::uint8_t>(id);
    return static_cast<std::size_t>((bits & kOpaquePipelineDoubleSidedBit) != 0 ? 1u : 0u)
         | static_cast<std::size_t>((bits & kOpaquePipelineMaskedBit) != 0 ? 2u : 0u);
}

// MATERIAL_COMPOSITE in mesh_material.glsli, and the values it takes.
inline constexpr std::uint32_t kMaterialCompositeConstant = 2;
enum class MaterialComposite : std::uint32_t
{
    Opaque = 0,
    Blended = 1,
    Decal = 2,
};

[[nodiscard]] constexpr MaterialComposite CompositeOf(MeshLayer layer)
{
    switch (layer)
    {
        case MeshLayer::Opaque: return MaterialComposite::Opaque;
        case MeshLayer::Decal: return MaterialComposite::Decal;
        case MeshLayer::Blended: return MaterialComposite::Blended;
    }
    return MaterialComposite::Opaque;
}

// Where a draw's surfaces get what they reflect: REFLECTION_SOURCE in reflection_sampling.glsli.
enum class ReflectionSource : std::uint32_t
{
    Nothing,
    // The pictures of the view's rooms.
    Rooms,
    // The image the Mirrored phase drew, for a material shader with a mirrored stage.
    MirroredImage,
    Count,
};

// What a draw's shaders do beyond its layer and material, so that one that needs none of it runs none of it.
// The first two index an array: 0 without, 1 with. DrawnInPart is the item's (VariantOf), the others the view's.
struct MeshDrawVariant
{
    std::size_t DrawnInPart = 0;
    std::size_t LightImages = 0;
    ReflectionSource Reflections = ReflectionSource::Nothing;
};

// The state one layer's pipeline has before it is given shaders, a layout and formats, by an OpaquePipelineId's bits.
[[nodiscard]] GraphicsPipelineDesc MeshLayerPipelineState(MeshLayer layer, std::size_t pipelineId,
                                                          MeshDrawVariant variant);

class MeshForwardPass
{
public:
    // `bindings` backs set 2 of the pipeline layout; it must be set up (at
    // least dummy-backed) before this call, or the pass stays inert and
    // draws nothing.
    void Setup(const RendererServices& services, LightBindings& bindings);
    // The frame's posed skinned geometry, produced by the Offscreen pose
    // feature. Null (or not Ready) draws skinned items at rest -- the
    // pre-pose behavior, and the fallback when a dispatch was skipped.
    void SetSkinnedPoses(const SkinnedPoseFrameData* poses) { Poses = poses; }
    // The slots marks draw from. Null for a host that leaves none.
    void SetDecalMarks(const DecalMarkBuffers* marks) { Marks = marks; }
    // The frame's rings on fluids. Null for a host that shows none.
    void SetFluidRipples(const FluidRippleMap* ripples) { Ripples = ripples; }

    // Everything one Draw call reads, so hosts replaying one queue under
    // several cameras rebuild only this. `SkinnedMeshes` resolves items whose
    // SkinnedMesh handle is valid (rest geometry when no pose is bound); null
    // makes those items skip, and a host with no skinned content passes
    // nothing.
    struct DrawContext
    {
        const CameraRenderData& Camera;
        const RenderLightSet& Lights;
        const RenderQueue& Queue;
        StaticMeshCache& Meshes;
        MaterialCache& Materials;
        const SkinnedMeshCache* SkinnedMeshes = nullptr;
        // Multiplies the base colour of everything in the queue.
        Vec4 BaseColorScale = Vec4{ 1.0f, 1.0f, 1.0f, 1.0f };
        // Nonzero draws the queue into the outline mask instead of shading it,
        // writing this slot where the surface passes the scene's depth.
        std::uint8_t OutlineStyleSlot = 0;
    };
    // The totals of one of the draws below, counted by run.
    struct DrawStats
    {
        uint32_t QueueItems = 0;
        uint32_t DrawCalls = 0;
        uint32_t Triangles = 0;
        uint32_t PipelineSwitches = 0;
        // Push-constant uploads. Equal to DrawCalls until the pass skips
        // redundant material state; the counter exists to show exactly that.
        uint32_t MaterialSwitches = 0;
        // A queue's opaque or blended items recorded no draws at all, for want of pipelines or
        // frame scratch, so a frame that lost its scene does not read as a cheap one.
        bool Skipped = false;
        // Of QueueItems, the opaque and blended ones left undrawn. RenderFrameHealth counts lost decals.
        uint32_t InstancesDropped = 0;
    };

    // Each binds all it draws with, so whatever records between them is free to bind its own.
    // Every queue's opaque items, then the decals of all the queues in one order (OrderDecalsOfQueues). The blended
    // items go over all of it.
    DrawStats DrawOpaqueThenDecals(const FrameContext& frame, std::span<const DrawContext> queues);
    DrawStats DrawBlended(const FrameContext& frame, const DrawContext& ctx);
    // What the blended items mirror, by their shaders' mirrored stages, into a scope with no depth. Comes between the
    // other two, on scratch DrawBlended can spare: without it nothing draws, which only the scratch counts.
    DrawStats DrawMirrored(const FrameContext& frame, const DrawContext& ctx);
    // What the polished opaque items mirror on screen, by their shaders' polished stages, added over them. Comes
    // before DrawBlended, on scratch that can spare. Without the scene's depth and copy to read nothing draws.
    DrawStats DrawPolished(const FrameContext& frame, const DrawContext& ctx);
    // Opaque, decals and blended, for a host that draws its whole scene in one scope.
    void Draw(const FrameContext& frame, std::span<const DrawContext> queues);

    // What the blended items' material shaders read of the scene. Nothing while a debug view is
    // up: those draw no material shader, and write depth.
    [[nodiscard]] static SceneReads BlendedReadsOfScene(const RenderQueue& queue, const MaterialCache& materials,
                                                        const RenderLightSet& lights);
    // What DrawPolished would read of it: nothing where no item is polished, or no room is there to reflect.
    [[nodiscard]] static SceneReads PolishedReadsOfScene(const RenderQueue& queue, const MaterialCache& materials,
                                                         const RenderLightSet& lights);

    // A frame's outline queues, lowest priority first, inside the mask's scope that
    // RecordOutlineMask opens. The runtime feature and an editor view share it.
    void DrawOutlineMask(const FrameContext& frame, const CameraRenderData& camera, StaticMeshCache& meshes,
                         MaterialCache& materials, const SkinnedMeshCache* skinnedMeshes, OutlineFrame& outlines);
    void Teardown();

private:
    // `count` entries of the layer's order, from `first`.
    void DrawRuns(const FrameContext& frame, const DrawContext& ctx, const SortedMeshLayer& sorted, uint32_t first,
                  std::size_t count, std::optional<VkDeviceSize> viewUniforms);
    void DrawDecalsOf(const FrameContext& frame, std::span<const DrawContext> queues);
    // Binds all that one layer of a queue draws with, `order` over `items`. How many of them the
    // frame scratch carried: draws past that have no instance data to read, and zero draws nothing.
    [[nodiscard]] uint32_t BeginLayer(const FrameContext& frame, const DrawContext& ctx, MeshLayer layer,
                                      std::span<const RenderQueueItem> items, std::span<const uint32_t> order,
                                      std::optional<VkDeviceSize> viewUniforms);
    void CountUndrawn(MeshLayer layer, uint32_t asked, uint32_t streamed);
    void ForgetLastRecording();
    // False while the pass has nothing to draw with.
    [[nodiscard]] bool BeginRecording(const FrameContext& frame);
    [[nodiscard]] DrawStats FinishRecording();
    // Makes the queue's outline slot and debug view those the pipelines and uniforms are chosen by.
    void ActivateQueue(const DrawContext& ctx);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    void ClearForOverdraw(const FrameContext& frame, std::span<const DrawContext> queues) const;
#endif
    [[nodiscard]] bool EnsureShadedPipelines(const FrameContext& frame, MeshLayer layer, MeshDrawVariant variant);
    [[nodiscard]] bool EnsureOutlineMaskPipelines(const FrameContext& frame, std::size_t inPart);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    [[nodiscard]] bool EnsureDebugPipelines(const FrameContext& frame, bool overdraw, MeshDrawVariant variant);
#endif
    // Created when a link is first active or an item drawn in part first queued, so a game with
    // neither pays nothing for them. All modules or none.
    [[nodiscard]] bool EnsureDrawnInPartShaders();
    // Created when NeedsLightImageFamily first asks for them. All modules or none.
    [[nodiscard]] bool EnsureLightImageShaders();
    void DestroyShaders(std::size_t inPart);
    void DestroyLightImageShaders();
    // The families one variant draws with: the outline mask's, the debug view's, or the shaded ones.
    [[nodiscard]] bool EnsureVariant(const FrameContext& frame, MeshLayer layer, MeshDrawVariant variant);
    // For every layer: any may be the first to draw with it.
    [[nodiscard]] bool EnsureVariantOfEveryLayer(const FrameContext& frame, MeshDrawVariant variant);
    // And drawn in part too, if that family is there.
    [[nodiscard]] bool EnsureVariantWholeAndInPart(const FrameContext& frame, MeshDrawVariant variant);
    void RecordOnDemandBuild(OnDemandFamilyState& family, bool built, std::string_view failure) const;
    // The families the view's items draw with, for each variant they use.
    [[nodiscard]] bool EnsureFamilies(const FrameContext& frame, const DrawContext& ctx, MeshLayer layer);
    // Those built on demand, in this order: each also builds its crosses with the ones before it.
    void EnsureDrawnInPartFamily(const FrameContext& frame, const RenderQueue& queue);
    void EnsureLightImageFamily(const FrameContext& frame, const RenderLightSet& lights);
    void EnsureRoomReflectionFamily(const FrameContext& frame, const RenderLightSet& lights);
    [[nodiscard]] std::optional<Plane> DrawnClipPlane(const RenderQueueItem& item) const
    {
        return ::DrawnClipPlane(DrawnInPartFamily, item.ClipPlane);
    }
    // The view's, and drawn in part if the item is, unless the family for that did not build.
    [[nodiscard]] MeshDrawVariant VariantOf(const RenderQueueItem& item) const
    {
        MeshDrawVariant variant = ViewVariant;
        variant.DrawnInPart = DrawnInPartFamily == OnDemandFamilyState::Ready && item.IsDrawnInPart() ? 1u : 0u;
        return variant;
    }
    [[nodiscard]] ScratchTag ViewUniformsTag() const
    {
        return ActiveOutlineSlot != 0 ? ScratchTag::OutlineViewUniforms : ScratchTag::ForwardViewUniforms;
    }
    [[nodiscard]] std::optional<VkDeviceSize> UploadViewUniforms(const FrameContext& frame, const DrawContext& ctx,
                                                                 ScratchTag tag);
    // What an instance stream is charged to, and how many of `asked` the layer may take.
    [[nodiscard]] ScratchTag InstancesTag(MeshLayer layer) const;
    [[nodiscard]] uint32_t InstancesAllowed(MeshLayer layer, uint32_t asked) const;
    // Returns how many instances the slice had room for. A short grant is a prefix of the draw
    // order: every run left over would need the space it just proved is gone.
    [[nodiscard]] uint32_t BindInstanceStream(const FrameContext& frame, ScratchTag tag,
                                              std::span<const RenderQueueItem> items,
                                              std::span<const uint32_t> order);
    void BindFrameState(const FrameContext& frame, VkDeviceSize uniformOffset);
    struct ItemGeometry
    {
        BufferHandle Vertices;
        BufferHandle Indices;
        uint32_t IndexOffset = 0;
        uint32_t IndexCount = 0;
    };
    // None when what the item draws is not resident.
    [[nodiscard]] std::optional<ItemGeometry> GeometryOf(const DrawContext& ctx, const RenderQueueItem& item) const;
    void RecordItem(const FrameContext& frame, const DrawContext& ctx, const RenderQueueItem& item, MeshLayer layer,
                    uint32_t firstInstance, uint32_t instanceCount);
    void SubmitItem(const FrameContext& frame, const DrawContext& ctx, const RenderQueueItem& item,
                    const Material& material, VkPipeline pipeline, uint32_t firstInstance, uint32_t instanceCount);
    [[nodiscard]] VkPipeline SelectPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                            const Material& material, const RenderQueueItem& item, MeshLayer layer);
    [[nodiscard]] VkPipeline MaterialShaderPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                                    MaterialShaderId id, OpaquePipelineId pipelineId,
                                                    MeshDrawVariant variant, MeshLayer layer);
    // Whether a fragment stage that does not discard behind the item's plane still draws only what is before it.
    [[nodiscard]] bool CutsWithoutFragmentStage(const RenderQueueItem& item) const;
    [[nodiscard]] bool DrawsWithMaterialShader(const Material& material, const RenderQueueItem& item) const;
    [[nodiscard]] bool HasMirroredStage(const DrawContext& ctx, const RenderQueueItem& item) const;
    void ReleaseMaterialShaderFamilies();

    VulkanBufferService* Buffers = nullptr;
    VulkanDescriptorCache* Descriptors = nullptr;
    Logger* Log = nullptr;
    GpuFrameScratch* Scratch = nullptr;
    RenderFrameHealth* Health = nullptr;
    VulkanPipelineCache* Pipelines = nullptr;
    VulkanShaderCache* Shaders = nullptr;
    LightBindings* Bindings = nullptr;
    const SkinnedPoseFrameData* Poses = nullptr;
    const DecalMarkBuffers* Marks = nullptr;
    const FluidRippleMap* Ripples = nullptr;
    VkDevice Device = VK_NULL_HANDLE;

    // The modules of one clip variant. Each variant owns its handles, though
    // clip distances leave the fragment code of a half the same as of a whole mesh.
    struct ForwardShaders
    {
        ShaderHandle Vertex;
        ShaderHandle Fragment;
        ShaderHandle OutlineMaskVertex;
        ShaderHandle OutlineMaskFragment;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        ShaderHandle DebugFragment;
#endif

        [[nodiscard]] bool Complete() const
        {
            return Vertex.IsValid() && Fragment.IsValid() && OutlineMaskVertex.IsValid()
#ifdef SENCHA_ENABLE_RENDER_PROFILING
                && DebugFragment.IsValid()
#endif
                && OutlineMaskFragment.IsValid();
        }
    };
    std::array<ForwardShaders, kClipVariantCount> ShaderSets;
    MeshClipMethod ClipMethod = MeshClipMethod::Discard;
    OnDemandFamilyState DrawnInPartFamily = OnDemandFamilyState::NotBuilt;
    // The fragment modules with the light image loop, one per clip variant.
    struct LightImageShaders
    {
        ShaderHandle Fragment;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
        ShaderHandle DebugFragment;
#endif

        [[nodiscard]] bool Complete() const
        {
            return Fragment.IsValid()
#ifdef SENCHA_ENABLE_RENDER_PROFILING
                && DebugFragment.IsValid()
#endif
                ;
        }
    };
    std::array<LightImageShaders, kClipVariantCount> LightImageShaderSets;
    OnDemandFamilyState LightImageFamily = OnDemandFamilyState::NotBuilt;
    // Needs no modules of its own: a specialization constant tells its pipelines from the others.
    OnDemandFamilyState RoomReflectionFamily = OnDemandFamilyState::NotBuilt;
    // What EnsureFamilies found the view's draws to need, of the families that built.
    MeshDrawVariant ViewVariant{};
    // The DrawContext's slot, for the frame uniform and the family selection.
    std::uint8_t ActiveOutlineSlot = 0;
    VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
    template <std::size_t Count>
    using ByClip = std::array<PipelineVariantSet<Count, AttachmentFormatKey>, kClipVariantCount>;
    template <std::size_t Count>
    using ByLightImagesAndClip = std::array<ByClip<Count>, kLightImageVariantCount>;
    // One shader's pipelines for every layer. Decals and blended items draw over what is there:
    // depth test on, depth write off, premultiplied over.
    struct LayerPipelines
    {
        // One variant per OpaquePipelineId: lit and unlit, back-face culled and
        // double-sided, opaque and alpha-masked.
        ByClip<kOpaquePipelineCount> Opaque;
        ByClip<kOverOpaquePipelineCount> Decal;
        ByClip<kOverOpaquePipelineCount> Blended;

        template <typename BuildFn>
        [[nodiscard]] bool Ensure(MeshLayer layer, std::size_t inPart, const AttachmentFormatKey& formats,
                                  BuildFn&& build)
        {
            switch (layer)
            {
                case MeshLayer::Opaque: return Opaque[inPart].Ensure(formats, build);
                case MeshLayer::Decal: return Decal[inPart].Ensure(formats, build);
                case MeshLayer::Blended: return Blended[inPart].Ensure(formats, build);
            }
            return false;
        }
        [[nodiscard]] VkPipeline Get(MeshLayer layer, std::size_t inPart, OpaquePipelineId id) const
        {
            switch (layer)
            {
                case MeshLayer::Opaque: return Opaque[inPart].Get(static_cast<std::size_t>(id));
                case MeshLayer::Decal: return Decal[inPart].Get(OverOpaquePipelineIndex(id));
                case MeshLayer::Blended: return Blended[inPart].Get(OverOpaquePipelineIndex(id));
            }
            return VK_NULL_HANDLE;
        }
    };
    // By the Reflections of a MeshDrawVariant.
    class LayerPipelinesByReflections
    {
    public:
        [[nodiscard]] LayerPipelines& operator[](ReflectionSource source)
        {
            return Pipelines[static_cast<std::size_t>(source)];
        }

    private:
        std::array<LayerPipelines, static_cast<std::size_t>(ReflectionSource::Count)> Pipelines;
    };
    // [LightImages][Reflections] of a MeshDrawVariant.
    std::array<LayerPipelinesByReflections, kLightImageVariantCount> ShadedPipelines;
    // Which of a material shader's pipelines a draw takes.
    struct MaterialPipelineKey
    {
        AttachmentFormatKey Formats;
        MeshLayer Layer = MeshLayer::Opaque;
        std::size_t DrawnInPart = 0;
        ReflectionSource Reflections = ReflectionSource::Nothing;
        OpaquePipelineId Pipeline = OpaquePipelineId::StandardLitBack;

        friend bool operator==(const MaterialPipelineKey&, const MaterialPipelineKey&) = default;
    };
    // A fragment stage that draws surfaces a second time, for something of its own, where another stage shades them.
    struct SecondStage
    {
        ShaderHandle Fragment;
        OnDemandPipelines<MaterialPipelineKey> Pipelines;
        bool Failed = false;
    };
    // What one is built from.
    struct SecondStageSource
    {
        std::string_view Name;
        std::span<const std::uint32_t> FragmentSpirv;
        ShaderHandle Vertex;
        MeshLayer Layer = MeshLayer::Opaque;
        // How its pipelines differ from those that shade the layer.
        void (*AdjustState)(GraphicsPipelineDesc& desc) = nullptr;
        std::string_view FailureConsequence;
    };
    [[nodiscard]] VkPipeline SecondStagePipeline(const FrameContext& frame, SecondStage& stage,
                                                 const SecondStageSource& source, const RenderQueueItem& item);
    [[nodiscard]] VkPipeline MirroredPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                              const Material& material, const RenderQueueItem& item);
    [[nodiscard]] VkPipeline PolishedPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                              const Material& material, const RenderQueueItem& item);
    using PipelineOfMaterial = VkPipeline (MeshForwardPass::*)(const FrameContext&, const MaterialShaderCatalog&,
                                                               const Material&, const RenderQueueItem&);
    // SecondStageOrder over `items`, a draw for each of SecondStageRuns, on scratch DrawBlended can spare.
    DrawStats DrawSecondStage(const FrameContext& frame, const DrawContext& ctx, std::span<const RenderQueueItem> items,
                              PipelineOfMaterial pipelineOf);
    // Of materials without a shader of their own.
    SecondStage BuiltInPolished;
    // Cull and mask axes, the same two the debug families vary over.
    ByClip<kDebugPipelineCount> OutlineMaskPipelines;
    // Discarding behind a plane needs the fragment code, so without clip distances a
    // half of a material shader's mesh draws with the built-in shading.
    struct MaterialShaderFamily
    {
        ShaderHandle Fragment;
        // Of a shader with a vertex stage of its own.
        std::array<ShaderHandle, kClipVariantCount> Vertex;
        OnDemandPipelines<MaterialPipelineKey> Pipelines;
        bool Failed = false;
        SecondStage Mirrored;
        SecondStage Polished;
    };
    std::vector<MaterialShaderFamily> MaterialShaderFamilies;
    // Null where the built-in shading draws instead: the catalog does not have the shader, or it did not build.
    [[nodiscard]] MaterialShaderFamily* MaterialFamilyOf(const MaterialShaderCatalog& shaders, MaterialShaderId id);
    // Makes the module on first use. False when it could not be made.
    [[nodiscard]] bool EnsureStage(ShaderHandle& stage, std::span<const std::uint32_t> spirv,
                                   std::string_view name) const;
    // The shader's own vertex stage, or the mesh's where it has none.
    [[nodiscard]] ShaderHandle MaterialVertexStage(MaterialShaderFamily& family, const MaterialShaderType& type,
                                                   std::size_t inPart);
    // Builds what the materials that have come since draw with in this view. One that waited for its first draw would
    // hold up the frame it is first seen in.
    void BuildNewMaterialShaders(const FrameContext& frame, const MaterialCache& materials);
    std::uint64_t MaterialShaderStamp = 0;
    // What BuildNewMaterialShaders last ran for.
    struct MaterialShadersBuilt
    {
        std::uint64_t Materials = 0;
        AttachmentFormatKey Formats;
        ReflectionSource Reflections = ReflectionSource::Nothing;

        friend bool operator==(const MaterialShadersBuilt&, const MaterialShadersBuilt&) = default;
    };
    MaterialShadersBuilt BuiltFor;
    // Per-view draw order for the transparent list, retained across frames so
    // the per-view sort does not reallocate.
    std::vector<std::uint32_t> TransparentOrder;
    std::vector<std::uint64_t> TransparentKeys;
    // What a DrawSecondStage draws, kept for the same reason.
    std::vector<std::uint32_t> SecondStageOrder;
    std::vector<RenderQueueRun> SecondStageRuns;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    // The debug families carry the cull and alpha-mask axes and drop the
    // lit/unlit one -- the channel itself is a frame-uniform value, not a
    // pipeline variant. A queue item's pipeline id is folded down to those two
    // bits by DebugPipelineIndex before indexing them. Masking has to survive
    // into the debug views or they describe geometry the lit pass cut away.
    // Overdraw counts fragments and shades none, so it has no light image variant.
    ByLightImagesAndClip<kDebugPipelineCount> DebugPipelines;
    ByClip<kDebugPipelineCount> OverdrawPipelines;
    RenderDebugView ActiveDebugView = RenderDebugView::None;
#endif
    MeshDrawSubmitter Submitter;
    // One per queue of the DrawOpaqueThenDecals being recorded: a queue's decals draw with the block its
    // opaque items did. Kept so a frame allocates nothing.
    std::vector<std::optional<VkDeviceSize>> ViewUniformsByQueue;
    // How those queues' decals follow one another, and what working that out reads; kept for the same reason.
    std::vector<SortedMeshLayer> DecalsByQueue;
    std::vector<DecalStretch> DecalStretches;
    std::vector<uint32_t> DecalsTaken;
    // Frame scratch those queues' decals and the second stages leave free, for the blended items drawn after them.
    ScratchNeed RoomKeptForBlended{};
    // Of the draw being recorded.
    DrawStats Stats;
};
