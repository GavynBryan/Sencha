#pragma once

struct RenderFrameHealth;

#include <graphics/vulkan/MeshDrawSubmitter.h>
#include <graphics/vulkan/PipelineVariantSet.h>
#include <graphics/vulkan/Renderer.h>
#include <graphics/vulkan/VulkanShaderCache.h>
#include <render/outline/OutlineFrame.h>
#include <render/extract/Camera.h>
#include <render/pass/LightBindings.h>
#include <graphics/vulkan/MeshClip.h>
#include <render/FluidRippleMap.h>
#include <render/MaterialCache.h>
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
#include <string_view>

struct GpuSpotShadow
{
    Mat4 ViewProjection;
    Vec4 AtlasScaleBias;
    Vec4 SamplingParams;
};

struct GpuPointShadow
{
    Vec4 PositionFar;
    Vec4 Params;
};

// One upload per VIEW, not per frame: the pass uploads this at the top of every
// Draw, and the editor issues several Draws per frame (one per viewport, plus
// per context zone). Anything genuinely constant across the whole frame is
// still uploaded once per view here -- there is no frame-scoped block.
struct MeshViewUniforms
{
    Mat4 EyeRelativeViewProjection;
    Vec4 ViewPositionTime;
    Vec4 AmbientSky;
    Vec4 AmbientGround;
    std::array<float, 4> SceneDepthTerms{}; // DepthTermsOf the view's projection
    float DiffuseWrap = 0.0f;
    float MinAmbient = 0.0f;
    float ShadowDarkness = 1.0f;
    std::uint32_t BakedDirectEnabled = 1;
    std::uint32_t LightCount = 0;
    std::uint32_t LightImageCount = 0;
    // The copy of the opaque scene a blended surface may sample; UINT32_MAX where there is none.
    std::uint32_t SceneColorIndex = UINT32_MAX;
    std::uint32_t LightPad2 = 0;
    GpuLight Lights[kMaxForwardLights];
    std::uint32_t SpotShadowCount = 0;
    std::uint32_t BakedAoEnabled = 1;
    std::uint32_t ShadowPad1 = 0;
    std::uint32_t ShadowPad2 = 0;
    GpuSpotShadow SpotShadows[kMaxSpotShadows];
    std::uint32_t PointShadowCount = 0;
    std::uint32_t PointShadowPad0 = 0;
    std::uint32_t PointShadowPad1 = 0;
    std::uint32_t PointShadowPad2 = 0;
    GpuPointShadow PointShadows[kMaxPointShadows];
    std::uint32_t ProbeVolumeCount = 0;
    std::uint32_t ProbePad0 = 0;
    std::uint32_t ProbePad1 = 0;
    std::uint32_t ProbePad2 = 0;
    GpuProbeVolume ProbeVolumes[kMaxActiveProbeVolumes];
    std::uint32_t DebugView = 0;
    std::uint32_t OutlineStyleSlot = 0;
    // The scene's depth, while a blended surface may sample it; UINT32_MAX otherwise.
    std::uint32_t SceneDepthIndex = UINT32_MAX;
    // Of the FluidRippleMap the next two place; UINT32_MAX while there is none to sample.
    std::uint32_t FluidRippleIndex = UINT32_MAX;
    Vec4 FluidRippleU;
    Vec4 FluidRippleV;
    // These two last, so a view with none uploads nothing for them.
    GpuLightImage LightImages[kMaxLightImages];
    OpeningCut OpeningCuts[kMaxOpeningCuts];
};

// The transparent family varies over the opaque family's low two axes -- bit 0
// double-sided, bit 1 unlit -- and never the mask bit, since the alpha modes
// are exclusive. Folding an opaque id keeps the classifier in one place.
inline constexpr std::size_t kTransparentPipelineCount = 4;

[[nodiscard]] constexpr std::size_t TransparentPipelineIndex(OpaquePipelineId id)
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

// Binding 1 of the mesh vertex input: one entry per drawn instance, written
// into per-frame scratch by BindInstanceStream.
struct MeshInstanceData
{
    Mat4 World;
    // Remaps the mesh's lightmap UVs into its atlas rect (uv * xy + zw);
    // identity for cooked cells, whose UVs are absolute atlas coordinates.
    Vec4 LightmapScaleBias;
};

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
        Vec4 Tint = Vec4{ 1.0f, 1.0f, 1.0f, 1.0f };
        // Nonzero draws the queue into the outline mask instead of shading it,
        // writing this slot where the surface passes the scene's depth.
        std::uint8_t OutlineStyleSlot = 0;
    };
    // One Draw's totals, counted by run.
    struct DrawStats
    {
        uint32_t QueueItems = 0;
        uint32_t DrawCalls = 0;
        uint32_t Triangles = 0;
        uint32_t PipelineSwitches = 0;
        // Push-constant uploads. Equal to DrawCalls until the pass skips
        // redundant material state; the counter exists to show exactly that.
        uint32_t MaterialSwitches = 0;
        // Set when there were items and no draws at all were recorded:
        // missing pipelines, or a frame-scratch request it could not serve.
        // The instances that went unrendered as a result are counted too, so
        // a frame that dropped its scene cannot read as a cheap frame.
        bool Skipped = false;
        uint32_t InstancesDropped = 0;
    };

    // The queue's two halves. Each binds all it draws with, so whatever records between them
    // is free to bind its own. The blended half goes over every opaque surface of the view.
    DrawStats DrawOpaque(const FrameContext& frame, const DrawContext& ctx);
    DrawStats DrawBlended(const FrameContext& frame, const DrawContext& ctx);
    // Both, for a host that draws its whole scene in one scope.
    void Draw(const FrameContext& frame, const DrawContext& ctx);

    // What the blended items' material shaders read of the scene. Nothing while a debug view is
    // up: those draw no material shader, and write depth.
    [[nodiscard]] static SceneReads BlendedReadsOfScene(const RenderQueue& queue, const MaterialCache& materials,
                                                        const RenderLightSet& lights);

    // A frame's outline queues, lowest priority first, inside the mask's scope that
    // RecordOutlineMask opens. The runtime feature and an editor view share it.
    void DrawOutlineMask(const FrameContext& frame, const CameraRenderData& camera, StaticMeshCache& meshes,
                         MaterialCache& materials, const SkinnedMeshCache* skinnedMeshes, OutlineFrame& outlines);
    void Teardown();

private:
    // Binds all that one half draws with, `order` over `items`. How many of them the frame
    // scratch carried: draws past that have no instance data to read, and zero draws nothing.
    [[nodiscard]] uint32_t BeginHalf(const FrameContext& frame, const DrawContext& ctx,
                                     std::span<const RenderQueueItem> items, std::span<const uint32_t> order,
                                     bool blended);
    // The half's totals, once its draws are recorded.
    [[nodiscard]] DrawStats FinishHalf();
    // `inPart` is a variant DrawnInPartVariant chooses: 1 for items drawn in part.
    // `images` is a light image variant, LightImageVariantOf.
    [[nodiscard]] bool EnsurePipelines(const FrameContext& frame, std::size_t inPart, std::size_t images);
    [[nodiscard]] bool EnsureTransparentPipelines(const FrameContext& frame, std::size_t inPart, std::size_t images);
    [[nodiscard]] bool EnsureOutlineMaskPipelines(const FrameContext& frame, std::size_t inPart);
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    [[nodiscard]] bool EnsureDebugPipelines(const FrameContext& frame, bool overdraw, std::size_t inPart,
                                            std::size_t images);
#endif
    // Created when a link is first active or an item drawn in part first queued, so a game with
    // neither pays nothing for them. All modules or none.
    [[nodiscard]] bool EnsureDrawnInPartShaders();
    // Created when a view first draws light images. All modules or none.
    [[nodiscard]] bool EnsureLightImageShaders();
    void DestroyShaders(std::size_t inPart);
    void DestroyLightImageShaders();
    // The families one variant draws with: the outline mask's, the debug view's, or the shaded ones.
    [[nodiscard]] bool EnsureVariant(const FrameContext& frame, std::size_t inPart, std::size_t images,
                                     bool blended);
    void RecordOnDemandBuild(OnDemandFamilyState& family, bool built, std::string_view failure) const;
    // The families the view's items draw with, for each variant they use.
    [[nodiscard]] bool EnsureFamilies(const FrameContext& frame, const DrawContext& ctx, bool blended);
    [[nodiscard]] std::optional<Plane> DrawnClipPlane(const RenderQueueItem& item) const
    {
        return ::DrawnClipPlane(DrawnInPartFamily, item.ClipPlane);
    }
    // The variant an item draws with: 1 when drawn in part, unless the family for them did not build.
    [[nodiscard]] std::size_t DrawnInPartVariant(const RenderQueueItem& item) const
    {
        return DrawnInPartFamily == OnDemandFamilyState::Ready && item.IsDrawnInPart() ? 1u : 0u;
    }
    [[nodiscard]] std::optional<VkDeviceSize> UploadViewUniforms(const FrameContext& frame, const DrawContext& ctx);
    // Returns how many instances the slice had room for. A short grant is a prefix of the draw
    // order: every run left over would need the space it just proved is gone.
    [[nodiscard]] uint32_t BindInstanceStream(const FrameContext& frame, std::span<const RenderQueueItem> items,
                                              std::span<const uint32_t> order);
    void BindFrameState(const FrameContext& frame, VkDeviceSize uniformOffset);
    void PublishDropped(uint32_t instances, bool skipped) const;
    void RecordItem(const FrameContext& frame, const DrawContext& ctx, const RenderQueueItem& item, bool blended,
                    uint32_t firstInstance, uint32_t instanceCount);
    [[nodiscard]] VkPipeline SelectPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                            const Material& material, const RenderQueueItem& item, bool blended);
    [[nodiscard]] VkPipeline MaterialShaderPipeline(const FrameContext& frame, const MaterialShaderCatalog& shaders,
                                                    MaterialShaderId id, const RenderQueueItem& item, bool blended);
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
    // The view's light image variant, for the family selection; zero when the family failed.
    std::size_t ActiveLightImages = 0;
    // The DrawContext's slot, for the frame uniform and the family selection.
    std::uint8_t ActiveOutlineSlot = 0;
    VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
    template <std::size_t Count>
    using ByClip = std::array<PipelineVariantSet<Count, AttachmentFormatKey>, kClipVariantCount>;
    template <std::size_t Count>
    using ByLightImagesAndClip = std::array<ByClip<Count>, kLightImageVariantCount>;
    // One variant per OpaquePipelineId: lit and unlit, back-face culled and
    // double-sided, opaque and alpha-masked.
    // The shaded families are indexed by light image variant, then clip variant.
    ByLightImagesAndClip<kOpaquePipelineCount> OpaquePipelines;
    // Blended geometry: depth test on, depth write off, premultiplied over.
    ByLightImagesAndClip<kTransparentPipelineCount> TransparentPipelines;
    // Cull and mask axes, the same two the debug families vary over.
    ByClip<kDebugPipelineCount> OutlineMaskPipelines;
    // Discarding behind a plane needs the fragment code, so without clip distances a
    // half of a material shader's mesh draws with the built-in shading.
    struct MaterialShaderFamily
    {
        ShaderHandle Fragment;
        ByClip<kOpaquePipelineCount> Opaque;
        ByClip<kTransparentPipelineCount> Transparent;
        bool Failed = false;
    };
    std::vector<MaterialShaderFamily> MaterialShaderFamilies;
    std::uint64_t MaterialShaderStamp = 0;
    // Per-view draw order for the transparent list, retained across frames so
    // the per-view sort does not reallocate.
    std::vector<std::uint32_t> TransparentOrder;
    std::vector<std::uint64_t> TransparentKeys;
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
    // The half being recorded.
    DrawStats Stats;
};
