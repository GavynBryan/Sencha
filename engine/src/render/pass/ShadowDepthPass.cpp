#include <render/pass/ShadowDepthPass.h>

#include <volk.h>

#include <core/logging/Logger.h>
#include <graphics/vulkan/DepthState.h>
#include <graphics/vulkan/RenderScope.h>
#include <graphics/vulkan/VulkanBufferService.h>
#include <graphics/vulkan/VulkanDescriptorCache.h>
#include <graphics/GpuFrameScratch.h>
#include <graphics/vulkan/VulkanPipelineCache.h>
#include <math/geometry/3d/Frustum.h>
#include <render/LightImageCasters.h>
#include <render/ShadowDrawOrder.h>
#include <shaders/kShadowDepthFragClipDiscardSpv.h>
#include <shaders/kShadowDepthFragSpv.h>
#include <shaders/kShadowDepthVertClipDiscardSpv.h>
#include <shaders/kShadowDepthVertClipDistanceSpv.h>
#include <shaders/kShadowDepthVertSpv.h>

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace
{
    // A light cannot cast past its range, so one sphere test rejects a caster
    // for every view of that light at once.
    [[nodiscard]] bool WithinLightRange(const Vec4& sphere, const Aabb3d& bounds)
    {
        const Vec3d center(sphere.X, sphere.Y, sphere.Z);
        // Distance from the light to the closest point of the box, clamped
        // per axis.
        Vec3d delta{};
        for (int axis = 0; axis < 3; ++axis)
        {
            const double value = center[axis];
            const double closest = std::clamp(value,
                                              static_cast<double>(bounds.Min[axis]),
                                              static_cast<double>(bounds.Max[axis]));
            delta[axis] = static_cast<float>(closest - value);
        }
        const double range = static_cast<double>(sphere.W);
        return delta.SqrMagnitude() <= range * range;
    }

    // A point face job names only its cube slot, so the light's position and
    // range come from the packed set the forward pass will sample.
    [[nodiscard]] bool FindPointLightSphere(const RenderLightSet& lights,
                                            std::uint32_t slot,
                                            Vec4& out)
    {
        const std::uint32_t pointType = static_cast<std::uint32_t>(GpuLightType::Point);
        for (std::uint32_t index = 0; index < lights.Count; ++index)
        {
            const GpuLight& light = lights.Lights[index];
            if (light.Type == pointType && light.ShadowIndex == slot)
            {
                out = light.PositionRange;
                return true;
            }
        }
        return false;
    }

    void RevokeGrant(RenderLightSet& lights, GpuLightType type,
                     std::uint32_t slot)
    {
        const std::uint32_t packedType = static_cast<std::uint32_t>(type);
        for (std::uint32_t index = 0; index < lights.Count; ++index)
        {
            GpuLight& light = lights.Lights[index];
            if (light.Type == packedType && light.ShadowIndex == slot)
                light.ShadowIndex = UINT32_MAX;
        }
    }

    // A spot view's tile belongs to a spot light or to a light image, whatever kind of light it carries.
    void RevokeSpotTile(RenderLightSet& lights, std::uint32_t slot)
    {
        RevokeGrant(lights, GpuLightType::Spot, slot);
        for (std::uint32_t index = 0; index < lights.LightImageCount; ++index)
        {
            GpuLight& light = lights.LightImages[index].Light;
            if (light.ShadowIndex == slot)
                light.ShadowIndex = UINT32_MAX;
        }
    }
}

void ShadowDepthPass::Setup(const RendererServices& services, LightBindings& bindings)
{
    Bindings = &bindings;
    Buffers = services.Buffers;
    Descriptors = services.Descriptors;
    Scratch = services.Scratch;
    PipelineCache = services.Pipelines;
    Shaders = services.Shaders;

    ClipMethod = MeshClipMethodOf(services.Device);
    Log = services.Logging != nullptr ? &services.Logging->GetLogger<ShadowDepthPass>() : nullptr;
    VertexShaders[0] = Shaders->CreateModuleFromSpirv(
        kShadowDepthVertSpv, kShadowDepthVertSpvWordCount, "Shadow depth vertex");
    FragmentShaders[0] = Shaders->CreateModuleFromSpirv(
        kShadowDepthFragSpv, kShadowDepthFragSpvWordCount, "Shadow depth fragment");

    PipelineLayout = Descriptors->GetDefaultPipelineLayout();
    Descriptors->RequireFrameUniformRange(sizeof(Mat4));

    // Compile the depth variants at load. The bias values come from cvars, so
    // this warms the defaults; a run that changes them rebuilds once through
    // EnsurePipelines rather than on the first frame that casts a shadow.
    (void)EnsurePipelines(RenderLightSet{}, 0);
}

bool ShadowDepthPass::EnsureClippedShaders()
{
    if (VertexShaders[1].IsValid() && FragmentShaders[1].IsValid())
        return true;
    const bool distance = ClipMethod == MeshClipMethod::ClipDistance;
    VertexShaders[1] = distance
        ? Shaders->CreateModuleFromSpirv(kShadowDepthVertClipDistanceSpv, kShadowDepthVertClipDistanceSpvWordCount,
                                         "Shadow depth vertex, clip distance")
        : Shaders->CreateModuleFromSpirv(kShadowDepthVertClipDiscardSpv, kShadowDepthVertClipDiscardSpvWordCount,
                                         "Shadow depth vertex, clip discard");
    FragmentShaders[1] = distance
        ? Shaders->CreateModuleFromSpirv(kShadowDepthFragSpv, kShadowDepthFragSpvWordCount, "Shadow depth fragment")
        : Shaders->CreateModuleFromSpirv(kShadowDepthFragClipDiscardSpv, kShadowDepthFragClipDiscardSpvWordCount,
                                         "Shadow depth fragment, clip discard");
    if (VertexShaders[1].IsValid() && FragmentShaders[1].IsValid())
        return true;
    Shaders->Destroy(VertexShaders[1]);
    Shaders->Destroy(FragmentShaders[1]);
    VertexShaders[1] = {};
    FragmentShaders[1] = {};
    return false;
}

void ShadowDepthPass::EnsureClippedFamily(const DrawContext& ctx)
{
    if (ClippedFamily == OnDemandFamilyState::Failed || !(ctx.Casters.ClippedItems || ctx.Casters.LinksActive))
        return;
    const bool built = EnsureClippedShaders() && EnsurePipelines(ctx.Lights, 1);
    ClippedFamily = built ? OnDemandFamilyState::Ready : OnDemandFamilyState::Failed;
    if (!built && Log != nullptr)
        Log->Error("The clipped shadow pipelines did not build; casters straddling links cast whole, and lights "
                   "carried through links cast no shadow");
}

bool ShadowDepthPass::EnsurePipelines(const RenderLightSet& lights, std::size_t clip)
{
    if (PipelineLayout == VK_NULL_HANDLE)
        return false;

    const ShadowDepthBias bias{ std::max(lights.ShadowBiasConstant, 0.0f),
                                std::max(lights.ShadowBiasSlope, 0.0f) };

    return Pipelines[clip].Ensure(bias, [&](std::size_t index) {
        GraphicsPipelineDesc desc{};
        desc.VertexShader = VertexShaders[clip];
        desc.FragmentShader = FragmentShaders[clip];
        desc.Layout = PipelineLayout;
        desc.VertexBindings = {
            { 0, sizeof(StaticMeshVertex), VK_VERTEX_INPUT_RATE_VERTEX },
            { 1, sizeof(Mat4), VK_VERTEX_INPUT_RATE_INSTANCE },
        };
        desc.VertexAttributes = {
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(StaticMeshVertex, Position) },
            { 3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0 },
            { 4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16 },
            { 5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32 },
            { 6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 48 },
        };
        desc.DepthTest = true;
        desc.DepthWrite = true;
        desc.DepthCompare = kNearestWins;
        desc.DepthBiasEnable = true;
        desc.DepthBiasConstantAwayFromEye = bias.Constant;
        desc.DepthBiasSlopeAwayFromEye = bias.Slope;
        desc.DepthFormat = VK_FORMAT_D16_UNORM;

        const auto variant = static_cast<ShadowPipelineId>(index);
        desc.CullMode = variant == ShadowPipelineId::DoubleSided
            ? VK_CULL_MODE_NONE
            : VK_CULL_MODE_BACK_BIT;
        desc.FrontFace = variant == ShadowPipelineId::FlippedBack
            ? VK_FRONT_FACE_CLOCKWISE
            : VK_FRONT_FACE_COUNTER_CLOCKWISE;
        return PipelineCache->GetGraphicsPipeline(desc);
    });
}

VkDeviceSize ShadowDepthPass::UploadView(const Mat4& viewProjection)
{
    const Mat4 transposed = viewProjection.Transposed();
    auto allocation = Scratch->AllocateUniform(sizeof(transposed),
                                               ScratchTag::ShadowViewUniforms);
    if (!allocation.IsValid())
        return VK_WHOLE_SIZE;
    std::memcpy(allocation.Mapped, &transposed, sizeof(transposed));
    return allocation.Offset;
}

void ShadowDepthPass::BindView(const FrameContext& frame, VkDeviceSize uniformOffset)
{
    const std::uint32_t dynamicOffset = static_cast<std::uint32_t>(uniformOffset);
    const VkDescriptorSet frameSet = Descriptors->GetFrameSet();
    vkCmdBindDescriptorSets(frame.Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineLayout,
                            0, 1, &frameSet, 1, &dynamicOffset);
}

void ShadowDepthPass::GatherVisibleCasters(const Mat4& viewProjection,
                                           const ShadowCasterSet& casters,
                                           StaticMeshCache& meshes,
                                           const Vec4* lightSphere)
{
    VisibleCasters.clear();

    const Frustum shadowFrustum = Frustum::FromViewProjection(viewProjection);
    for (std::uint32_t index = 0;
         index < static_cast<std::uint32_t>(casters.Items.size());
         ++index)
    {
        const ShadowCasterItem& caster = casters.Items[index];
        ++LastStats.CastersTested;
        if (lightSphere != nullptr && !WithinLightRange(*lightSphere, caster.WorldBounds))
            continue;
        if (!shadowFrustum.IntersectsAabb(caster.WorldBounds))
            continue;

        // Resolved here so the run walk can draw without re-checking, and so a
        // caster whose mesh is gone never opens a run.
        const GpuStaticMesh* mesh = meshes.Get(caster.Mesh);
        if (mesh == nullptr || caster.SectionIndex >= mesh->Sections.size())
            continue;

        ++LastStats.CastersVisible;
        VisibleCasters.push_back(index);
    }

    std::sort(VisibleCasters.begin(), VisibleCasters.end(),
              [&casters](std::uint32_t a, std::uint32_t b)
              {
                  return ShadowDrawOrderLess(casters.Items[a], casters.Items[b]);
              });
}

bool ShadowDepthPass::RecordView(const FrameContext& frame,
                                 const ViewTarget& target,
                                 const Mat4& viewProjection,
                                 const ShadowCasterSet& casters,
                                 StaticMeshCache& meshes,
                                 const Vec4* lightSphere,
                                 bool flipFrontFace)
{
    GatherVisibleCasters(viewProjection, casters, meshes, lightSphere);

    // Transforms for this view only, in run order, so identical draws are
    // adjacent and collapse into one instanced call.
    GpuFrameScratch::ElementAllocation stream;
    VkDeviceSize uniformOffset = VK_WHOLE_SIZE;
    if (!VisibleCasters.empty())
    {
        uniformOffset = UploadView(viewProjection);
        if (uniformOffset == VK_WHOLE_SIZE)
        {
            // Skipped before the target is touched: old contents stay valid
            // for whatever still samples them.
            return false;
        }
        stream = Scratch->AllocateVertexElements(
            static_cast<std::uint32_t>(VisibleCasters.size()), sizeof(Mat4),
            ScratchTag::ShadowInstanceTransforms);
        if (!stream.IsValid())
            return false;

        auto* transforms = static_cast<Mat4*>(stream.Grant.Mapped);
        for (std::uint32_t index = 0; index < stream.Count; ++index)
        {
            const ShadowCasterItem& caster = casters.Items[VisibleCasters[index]];
            transforms[index] = InstanceWorldWithClipPlane(caster.WorldMatrix, DrawnClipPlane(caster)).Transposed();
        }
        LastStats.CastersDropped +=
            static_cast<std::uint32_t>(VisibleCasters.size()) - stream.Count;
    }

    RenderScopeDesc scope{};
    scope.Area = target.RenderArea;
    scope.Depth.View = target.Attachment;
    scope.Depth.LoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    scope.Depth.StoreOp = VK_ATTACHMENT_STORE_OP_STORE;
    scope.Depth.Clear.depthStencil = kClearToFarPlane;
    const RenderScope rendering(frame, scope);

    // A view nothing casts into still renders: a cleared target is the
    // correct depth for "nothing occludes". The scope closes on the way out.
    if (stream.Count == 0)
        return true;
    BindView(frame, uniformOffset);

    vkCmdSetViewport(frame.Cmd, 0, 1, &target.Viewport);
    const VkRect2D scissor = target.RenderArea;
    vkCmdSetScissor(frame.Cmd, 0, 1, &scissor);

    const VkBuffer instanceBuffer = Buffers->GetBuffer(stream.Grant.Buffer);
    vkCmdBindVertexBuffers(frame.Cmd, 1, 1, &instanceBuffer, &stream.Grant.Offset);
    // The instance stream is per view, so what the submitter recorded for the
    // previous view no longer describes this command buffer's state.
    Submitter.Invalidate();

    for (std::uint32_t first = 0; first < stream.Count;)
    {
        const ShadowCasterItem& lead = casters.Items[VisibleCasters[first]];
        std::uint32_t last = first + 1;
        while (last < stream.Count
               && SameShadowDraw(lead, casters.Items[VisibleCasters[last]]))
        {
            ++last;
        }

        // Gathering proved the mesh resident and the section in range.
        const GpuStaticMesh* mesh = meshes.Get(lead.Mesh);
        const StaticMeshSection& section = mesh->Sections[lead.SectionIndex];

        MeshDrawCommand draw{};
        draw.Pipeline = Pipelines[ClipVariantOf(DrawnClipPlane(lead))].Get(
            static_cast<std::size_t>(SelectShadowPipeline(lead.DoubleSided, flipFrontFace)));
        if (draw.Pipeline == VK_NULL_HANDLE)
        {
            first = last;
            continue;
        }
        draw.VertexBuffer = Buffers->GetBuffer(mesh->VertexBuffer);
        draw.IndexBuffer = Buffers->GetBuffer(mesh->IndexBuffer);
        draw.IndexCount = section.IndexCount;
        draw.IndexOffset = section.IndexOffset;
        draw.InstanceCount = last - first;
        draw.FirstInstance = first;
        Submitter.Submit(frame.Cmd, draw);

        first = last;
    }
    return true;
}

void ShadowDepthPass::Draw(const FrameContext& frame, const DrawContext& ctx)
{
    LastStats = DrawStats{};
    Submitter.ClearTally();
    if (Bindings == nullptr)
        return;
    const bool drawSpots = Bindings->HasAtlas() && !ctx.Views.empty();
    const bool drawPoints = Bindings->HasCubePool() && !ctx.PointFaces.empty();
    if (!drawSpots && !drawPoints)
        return;

    // Only a recording failure leaves targets untouched, reported so cached
    // content is not sampled as fresh.
    if (!ctx.Casters.Items.empty() && !EnsurePipelines(ctx.Lights, 0))
    {
        for (const SpotShadowViewJob& view : ctx.Views)
            FailSpotView(view, ctx);
        for (const PointShadowFaceJob& face : ctx.PointFaces)
            FailPointFace(face, ctx);
        LastStats.Skipped = true;
        return;
    }

    EnsureClippedFamily(ctx);

    if (drawSpots)
        DrawSpotViews(frame, ctx);
    if (drawPoints)
        DrawPointFaces(frame, ctx);

    // Summed over every view this frame. Draws and the casters they cover are
    // separate numbers: their ratio is what says whether batching collapsed
    // anything.
    const MeshDrawTally& tally = Submitter.Tally();
    LastStats.CasterDraws = tally.Instances;
    LastStats.InstanceRuns = tally.Draws;
}

ShadowDepthPass::ViewTarget ShadowDepthPass::MakeSpotTarget(
    const SpotShadowViewJob& view) const
{
    ViewTarget target;
    target.Attachment = Bindings->GetAtlasView();
    target.RenderArea.offset = {
        static_cast<std::int32_t>(view.Allocation.X),
        static_cast<std::int32_t>(view.Allocation.Y),
    };
    target.RenderArea.extent = { view.Allocation.Size, view.Allocation.Size };
    const float innerExtent = static_cast<float>(view.Allocation.Size - 2u * kSpotShadowGuardTexels);
    target.Viewport = ViewportOver(static_cast<float>(view.Allocation.X + kSpotShadowGuardTexels),
                                   static_cast<float>(view.Allocation.Y + kSpotShadowGuardTexels),
                                   innerExtent, innerExtent);
    return target;
}

ShadowDepthPass::ViewTarget ShadowDepthPass::MakeCubeFaceTarget(
    const PointShadowFaceJob& face) const
{
    ViewTarget target;
    target.Attachment = Bindings->GetCubeFaceView(face.SlotIndex, face.Face);
    target.RenderArea.extent = {
        kPointShadowFaceExtent, kPointShadowFaceExtent };
    target.Viewport = ViewportOver(target.RenderArea.extent);
    return target;
}

void ShadowDepthPass::FailSpotView(const SpotShadowViewJob& view,
                                   const DrawContext& ctx)
{
    if (ctx.Residency != nullptr)
        ctx.Residency->MarkViewFailed(view.SlotIndex);
    RevokeSpotTile(ctx.Lights, view.SlotIndex);
    for (RenderLightSet* other : ctx.OtherViews)
        RevokeSpotTile(*other, view.SlotIndex);
}

void ShadowDepthPass::FailPointFace(const PointShadowFaceJob& face,
                                    const DrawContext& ctx)
{
    if (ctx.Residency != nullptr)
        ctx.Residency->MarkPointFaceFailed(face.SlotIndex, face.Face);
    RevokeGrant(ctx.Lights, GpuLightType::Point, face.SlotIndex);
    for (RenderLightSet* other : ctx.OtherViews)
        RevokeGrant(*other, GpuLightType::Point, face.SlotIndex);
}

const ShadowCasterSet* ShadowDepthPass::CastersOf(const SpotShadowViewJob& view, const ShadowCasterSet& all)
{
    if (!view.CarriedThrough.has_value())
        return &all;
    if (ClippedFamily != OnDemandFamilyState::Ready)
        return nullptr;
    LightImageCasterFilter(view.ViewProjection, *view.CarriedThrough).Gather(all, LightImageCasters);
    LastStats.CastersTested += static_cast<std::uint32_t>(all.Items.size());
    return &LightImageCasters;
}

void ShadowDepthPass::DrawSpotViews(const FrameContext& frame,
                                    const DrawContext& ctx)
{
    Bindings->TransitionAtlasForWrite(frame.Cmd);
    for (const SpotShadowViewJob& view : ctx.Views)
    {
        // Spot views cull against their own frustum only: the cone is
        // already what the frustum describes.
        const ShadowCasterSet* casters = CastersOf(view, ctx.Casters);
        if (casters == nullptr
            || !RecordView(frame, MakeSpotTarget(view), view.ViewProjection,
                           *casters, ctx.Meshes, nullptr, false))
        {
            FailSpotView(view, ctx);
            continue;
        }
        ++LastStats.ViewsRendered;
    }
    Bindings->TransitionAtlasForRead(frame.Cmd);
}

void ShadowDepthPass::DrawPointFaces(const FrameContext& frame,
                                     const DrawContext& ctx)
{
    Vec4 pointSphere{};
    Bindings->TransitionCubePoolForWrite(frame.Cmd);
    for (const PointShadowFaceJob& face : ctx.PointFaces)
    {
        const ViewTarget target = MakeCubeFaceTarget(face);
        const Vec4* sphere =
            FindPointLightSphere(ctx.Lights, face.SlotIndex, pointSphere)
                ? &pointSphere : nullptr;
        if (target.Attachment == VK_NULL_HANDLE
            || !RecordView(frame, target, face.ViewProjection, ctx.Casters,
                           ctx.Meshes, sphere, true))
        {
            FailPointFace(face, ctx);
            continue;
        }
        ++LastStats.PointFacesRendered;
    }
    Bindings->TransitionCubePoolForRead(frame.Cmd);
}

void ShadowDepthPass::Teardown()
{
    if (Shaders != nullptr)
    {
        for (std::size_t clip = 0; clip < kClipVariantCount; ++clip)
        {
            Shaders->Destroy(VertexShaders[clip]);
            Shaders->Destroy(FragmentShaders[clip]);
        }
    }
    VertexShaders = {};
    FragmentShaders = {};
    ClippedFamily = OnDemandFamilyState::NotBuilt;
    for (auto& family : Pipelines)
        family.Reset();
    PipelineLayout = VK_NULL_HANDLE;
    Bindings = nullptr;
}
