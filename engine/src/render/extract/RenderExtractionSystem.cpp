#include <render/extract/RenderExtractionSystem.h>

#include <render/MeshOverrides.h>
#include <render/MeshSweeps.h>
#include <render/MeshTints.h>
#include <render/PresentedWith.h>
#include <render/extract/ExtractedPose.h>
#include <render/extract/StraddlingMeshes.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>

#include <anim/SkinningPalette.h>

#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <assets/texture/TextureCache.h>
#include <render/decal_marks/DecalMarks.h>
#include <render/ZoneLightmapComponent.h>
#include <zone/DisplacedEntities.h>

#include <algorithm>
#include <optional>

namespace
{
std::size_t TableSlot(StoragePartitionId partition)
{
    return static_cast<std::size_t>(partition.Value);
}
} // namespace

void CollectZoneLightmaps(
    const World& world,
    const StoragePartitionSet& partitions,
    std::vector<ZoneLightmapBinding>& out)
{
    out.clear();
    if (!world.IsRegistered<ZoneLightmapComponent>())
        return;

    world.ForEachComponent<ZoneLightmapComponent>(
        [&](EntityId entity, const ZoneLightmapComponent& lightmap)
        {
            const StoragePartitionId partition = world.GetEntityPartition(entity);
            if (!partitions.Contains(partition))
                return;
            out.push_back(ZoneLightmapBinding{
                .Partition = partition,
                .Texture = lightmap.Texture,
                .Ao = lightmap.Ao,
            });
        });
}

void ResolveZoneLightmapIndices(
    std::span<const ZoneLightmapBinding> bindings,
    const TextureCache& textures,
    std::vector<std::pair<StoragePartitionId, ZoneLightmapIndices>>& out)
{
    out.clear();
    out.reserve(bindings.size());
    for (const ZoneLightmapBinding& binding : bindings)
    {
        ZoneLightmapIndices indices;
        const BindlessImageIndex lightmap =
            textures.GetBindlessIndex(binding.Texture);
        if (lightmap.IsValid())
            indices.Lightmap = lightmap.Value;
        const BindlessImageIndex ao = textures.GetBindlessIndex(binding.Ao);
        if (ao.IsValid())
            indices.Ao = ao.Value;
        out.emplace_back(binding.Partition, indices);
    }
}

void BuildZoneLightmapTable(
    std::span<const std::pair<StoragePartitionId, ZoneLightmapIndices>> resolved,
    std::vector<ZoneLightmapIndices>& table)
{
    table.clear();
    if (resolved.empty())
        return;

    std::size_t highest = 0;
    for (const auto& [partition, indices] : resolved)
        highest = std::max(highest, TableSlot(partition));

    table.resize(highest + 1, ZoneLightmapIndices{});
    for (const auto& [partition, indices] : resolved)
        table[TableSlot(partition)] = indices;
}

ZoneLightmapIndices LookupZoneLightmap(
    std::span<const ZoneLightmapIndices> table,
    StoragePartitionId partition)
{
    const std::size_t slot = TableSlot(partition);
    return slot < table.size() ? table[slot] : ZoneLightmapIndices{};
}

void RenderExtractionSystem::Extract(
    const World& world,
    const StoragePartitionSet& partitions,
    const RenderExtractCaches& caches,
    const CameraRenderData& camera,
    RenderQueue& queue,
    double interpolationAlpha,
    SkinnedPoseFrameData* skinnedPoses,
    OutlineFrame* outlines,
    const StraddlingMeshTable* straddling)
{
    if (!world.IsRegistered<WorldTransform>()
        || !world.IsRegistered<StaticMeshComponent>())
    {
        return;
    }

    ResolveLightmaps(world, partitions, caches.Textures);

    CollectDisplacedInto(world, partitions, Displaced);
    queue.SetLinksActive(straddling != nullptr && straddling->LinksActive());
    const bool straddlers = straddling != nullptr && !straddling->Empty();
    if (straddlers)
        straddling->WithholdFrom(Displaced);
    const ViewTarget target{ .Caches = caches, .Camera = camera, .Queue = queue, .Outlines = outlines };
    EmitStaticMeshes(world, partitions, target, interpolationAlpha);
    if (caches.SkinnedMeshes != nullptr && world.IsRegistered<SkinnedMeshComponent>())
        EmitSkinnedMeshes(world, partitions, target, interpolationAlpha, skinnedPoses);
    EmitDisplacedMeshes(world, target, interpolationAlpha, skinnedPoses);
    if (straddlers)
        EmitStraddlingMeshes(world, partitions, *straddling, target, interpolationAlpha, skinnedPoses);
}

void RenderExtractionSystem::ExtractStill(const World& world, const StoragePartitionSet& partitions,
                                          const RenderExtractCaches& caches, const CameraRenderData& camera,
                                          RenderQueue& queue)
{
    if (!world.IsRegistered<WorldTransform>() || !world.IsRegistered<StaticMeshComponent>())
        return;
    ResolveLightmaps(world, partitions, caches.Textures);
    queue.SetLinksActive(false);
    RenderExtractCaches authored = caches;
    authored.Marks = nullptr;
    authored.Tints = nullptr;
    authored.Sweeps = nullptr;
    EmitStillMeshes(world, partitions, ViewTarget{ .Caches = authored, .Camera = camera, .Queue = queue });
}

void RenderExtractionSystem::ResolveLightmaps(
    const World& world, const StoragePartitionSet& partitions,
    const TextureCache* textures)
{
    // Each resident zone owns its own baked atlas, so the indices are resolved
    // per partition and looked up per chunk. Resolving one atlas for the whole
    // world would stamp whichever zone happened to be visited last onto every
    // other zone's meshes.
    LightmapTable.clear();
    if (textures == nullptr)
        return;
    CollectZoneLightmaps(world, partitions, LightmapBindings);
    ResolveZoneLightmapIndices(LightmapBindings, *textures, ResolvedLightmaps);
    BuildZoneLightmapTable(ResolvedLightmaps, LightmapTable);
}

template <typename Renderer>
template <typename ChunkView>
RenderExtractionSystem::MeshColumns<Renderer> RenderExtractionSystem::MeshColumns<Renderer>::Of(ChunkView& view)
{
    return MeshColumns{ .Meshes = view.template Read<Renderer>(),
                        .Overrides = view.template TryRead<MeshOverrides>(),
                        .Roots = view.template TryRead<PresentedWith>() };
}

template <typename Renderer>
RenderExtractionSystem::MeshRow<Renderer> RenderExtractionSystem::MeshColumns<Renderer>::Row(EntityId entity,
                                                                                             std::uint32_t row) const
{
    return MeshRow<Renderer>{ .Entity = entity,
                              .Mesh = Meshes[row],
                              .Overrides = Overrides.empty() ? nullptr : &Overrides[row],
                              .PresentedWith = Roots.empty() ? EntityId{} : Roots[row].Root };
}

template <typename Renderer, typename Cache, typename PoseAt, typename BoundsInView, typename Configure>
std::optional<MeshDrawInstance> RenderExtractionSystem::EmitMesh(const MeshRow<Renderer>& row, const Cache& cache,
                                                                 PoseAt&& poseAt, BoundsInView&& boundsInView,
                                                                 const ViewTarget& target,
                                                                 const std::optional<Plane>& clipPlane,
                                                                 Configure&& configure)
{
    const Renderer& renderer = row.Mesh;
    if (!renderer.Visible || target.Camera.Excludes(row.Entity, row.PresentedWith, row.Image))
        return std::nullopt;

    const RenderExtractCaches& caches = target.Caches;
    const GpuStaticMesh* mesh = cache.Get(renderer.Mesh);
    const std::vector<MaterialHandle>* authored = caches.MaterialSets.Get(renderer.Materials);
    if (mesh == nullptr || authored == nullptr || authored->empty())
        return std::nullopt;
    const EffectiveMeshDraw drawn = ApplyMeshOverrides(row.Overrides, renderer.Materials, renderer.SectionMask,
                                                       *mesh, authored->size());
    const std::vector<MaterialHandle>* sectionMaterials =
        drawn.Materials == renderer.Materials ? authored : caches.MaterialSets.Get(drawn.Materials);
    if (sectionMaterials == nullptr || sectionMaterials->empty())
        return std::nullopt;

    const Transform3f& placed = poseAt();
    const Mat4 worldMatrix = placed.ToMat4();
    const std::optional<Aabb3d> worldBounds = boundsInView(*mesh, placed, worldMatrix);
    if (!worldBounds)
        return std::nullopt;

    const Vec3d center = worldBounds->Center();
    const Vec4 cameraSpaceCenter = target.Camera.View * Vec4(center.X, center.Y, center.Z, 1.0f);

    MeshDrawInstance instance;
    instance.WorldMatrix = worldMatrix;
    instance.WorldBounds = *worldBounds;
    instance.SectionMask = drawn.SectionMask;
    instance.CameraDepth = -cameraSpaceCenter.Z;
    instance.ClipPlane = clipPlane;
    if (caches.Tints != nullptr)
        instance.Tint = caches.Tints->On(row.Entity);
    if (caches.Sweeps != nullptr)
        instance.Sweep = SweepInWorld(caches.Sweeps->On(row.Entity), worldMatrix);
    configure(instance);
    EmitMeshSections(instance, *mesh, *sectionMaterials, caches.Materials, target.Queue);
    if (target.Outlines != nullptr)
        if (RenderQueue* mask = target.Outlines->QueueFor(row.Entity))
        {
            // The mask has no material, so what differs only by what its shader is told draws together there.
            MeshDrawInstance outlined = instance;
            outlined.Tint = {};
            outlined.Sweep = {};
            EmitMeshSections(outlined, *mesh, *sectionMaterials, caches.Materials, *mask);
        }
    return instance;
}

template <typename PoseAt>
void RenderExtractionSystem::EmitStaticMesh(const MeshRow<StaticMeshComponent>& row, PoseAt&& poseAt,
                                            ZoneLightmapIndices lightmap, const ViewTarget& target,
                                            const std::optional<Plane>& clipPlane)
{
    const RenderExtractCaches& caches = target.Caches;
    const auto boundsInView = [&](const GpuStaticMesh& mesh, const Transform3f&, const Mat4& world) {
        const Aabb3d bounds = TransformAabb(mesh.LocalBounds, world);
        return target.Camera.ViewFrustum.IntersectsAabb(bounds) ? std::optional(bounds) : std::nullopt;
    };
    const std::optional<MeshDrawInstance> drawn =
        EmitMesh(row, caches.Meshes, poseAt, boundsInView, target, clipPlane, [&](MeshDrawInstance& instance) {
            instance.Mesh = row.Mesh.Mesh;
            instance.LightmapTextureIndex = lightmap.Lightmap;
            instance.AoTextureIndex = lightmap.Ao;
            instance.LightmapScaleBias = row.Mesh.LightmapScaleBias;
            instance.DecalOrder = row.Mesh.DecalOrder;
        });
    if (!drawn.has_value() || caches.Marks == nullptr)
        return;
    if (const std::span<const DecalMarkDraw> marks = caches.Marks->On(row.Entity); !marks.empty())
        EmitMarkPieces(*drawn, *caches.Meshes.Get(row.Mesh.Mesh), marks, caches.Materials, target.Camera.ViewFrustum,
                       target.Queue);
}

// No lightmap and no atlas stamp: a skinned mesh moves, so it receives no baked light.
template <typename PoseAt>
void RenderExtractionSystem::EmitSkinnedMesh(const World& world, const MeshRow<SkinnedMeshComponent>& row,
                                             PoseAt&& poseAt, double poseAlpha, SkinnedPoseFrameData* skinnedPoses,
                                             const ViewTarget& target, PoseRegistration& registration,
                                             const std::optional<Plane>& clipPlane)
{
    const SkinnedMeshCache& meshes = *target.Caches.SkinnedMeshes;
    SkinnedMeshPose pose;
    const auto boundsInView = [&](const GpuStaticMesh&, const Transform3f& placed, const Mat4& placedMatrix) {
        pose = SkinnedMeshPoseOf(world, row.Entity, row.Mesh.Mesh, meshes, target.Caches.Skeletons);
        return SkinnedMeshBoundsInView(pose, row.Mesh.Mesh, meshes, static_cast<float>(poseAlpha), placed,
                                       placedMatrix, target.Camera.ViewFrustum);
    };
    EmitMesh(row, meshes, poseAt, boundsInView, target, clipPlane,
             [&](MeshDrawInstance& instance) {
                 instance.SkinnedMesh = row.Mesh.Mesh;
                 if (skinnedPoses == nullptr)
                     return;
                 if (!registration.Registered)
                 {
                     // The view that registers an instance ranks it by its own depth;
                     // a later view finding it keeps that rank.
                     const std::size_t registered = skinnedPoses->Instances.size();
                     registration.Slot =
                         RegisterSkinnedPose(target.Caches, pose, row.Mesh, row.Entity, poseAlpha, *skinnedPoses);
                     registration.Registered = true;
                     if (registration.Slot != UINT32_MAX && registration.Slot >= registered)
                         skinnedPoses->Instances[registration.Slot].CameraDepth = instance.CameraDepth;
                 }
                 instance.PoseSlot = registration.Slot;
             });
}

void RenderExtractionSystem::EmitStaticMeshes(const World& world, const StoragePartitionSet& partitions,
                                              const ViewTarget& target, double interpolationAlpha)
{
    const auto emitChunk = [&](auto& view, auto&& poseAt)
    {
        const auto columns = MeshColumns<StaticMeshComponent>::Of(view);
        const ZoneLightmapIndices lightmap = LookupZoneLightmap(LightmapTable, view.Partition());
        Displaced.ForEachRowDrawn(view, [&](uint32_t i) {
            EmitStaticMesh(columns.Row(view.Entity(i), i), [&] { return poseAt(i); }, lightmap, target);
        });
    };

    StaticMeshes.In(world).ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto transforms = view.template Read<WorldTransform>();
        emitChunk(view, [&](uint32_t i) -> const Transform3f& { return transforms[i].Value; });
    });

    InterpolatedStaticMeshes.In(world).ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto histories = view.template Read<WorldTransformHistory>();
        emitChunk(view, [&](uint32_t i) {
            return ResolvePresentationPose(histories[i], interpolationAlpha);
        });
    });
}

void RenderExtractionSystem::EmitStillMeshes(const World& world, const StoragePartitionSet& partitions,
                                             const ViewTarget& target)
{
    StaticMeshes.In(world).ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto columns = MeshColumns<StaticMeshComponent>::Of(view);
        if (!columns.Roots.empty())
            return;
        const auto transforms = view.template Read<WorldTransform>();
        const ZoneLightmapIndices lightmap = LookupZoneLightmap(LightmapTable, view.Partition());
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            if (columns.Meshes[i].AffectsBakedLighting && StandsStill(world, view.Entity(i)))
                EmitStaticMesh(columns.Row(view.Entity(i), i), [&]() -> const Transform3f& { return transforms[i].Value; },
                               lightmap, target);
        }
    });
}

void RenderExtractionSystem::EmitSkinnedMeshes(const World& world, const StoragePartitionSet& partitions,
                                               const ViewTarget& target, double interpolationAlpha,
                                               SkinnedPoseFrameData* skinnedPoses)
{
    const auto emitSkinnedChunk = [&](auto& view, auto&& poseAt)
    {
        const auto columns = MeshColumns<SkinnedMeshComponent>::Of(view);
        Displaced.ForEachRowDrawn(view, [&](uint32_t i) {
            PoseRegistration registration;
            EmitSkinnedMesh(world, columns.Row(view.Entity(i), i), [&] { return poseAt(i); }, interpolationAlpha,
                            skinnedPoses, target, registration);
        });
    };

    SkinnedMeshes.In(world).ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto transforms = view.template Read<WorldTransform>();
        // Placed where the last tick or presentation propagation left it. Its
        // pose is still the fixed tick's, so it is drawn between the last two
        // ticks like every other pose: a camera's child animates smoothly.
        emitSkinnedChunk(view, [&](uint32_t i) -> const Transform3f& { return transforms[i].Value; });
    });

    InterpolatedSkinnedMeshes.In(world).ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto histories = view.template Read<WorldTransformHistory>();
        emitSkinnedChunk(view, [&](uint32_t i) {
            return ResolvePresentationPose(histories[i], interpolationAlpha);
        });
    });
}

// What stands in these partitions' zones from another zone's storage, one
// lookup each. It has moved, so it samples no baked lighting.
void RenderExtractionSystem::EmitDisplacedMeshes(const World& world, const ViewTarget& target,
                                                 double interpolationAlpha, SkinnedPoseFrameData* skinnedPoses)
{
    const bool skinned = target.Caches.SkinnedMeshes != nullptr && world.IsRegistered<SkinnedMeshComponent>();
    for (const EntityId entity : Displaced.Standing)
    {
        const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity);
        if (transform == nullptr)
            continue;
        const auto poseAt = [&] { return ExtractedPoseOf(world, entity, *transform, interpolationAlpha); };
        const MeshOverrides* overrides = world.TryGetIfRegistered<MeshOverrides>(entity);
        const PresentedWith* presentedWith = world.TryGetIfRegistered<PresentedWith>(entity);
        const EntityId root = presentedWith != nullptr ? presentedWith->Root : EntityId{};
        if (const StaticMeshComponent* mesh = world.TryGet<StaticMeshComponent>(entity))
            EmitStaticMesh(MeshRow<StaticMeshComponent>{
                               .Entity = entity, .Mesh = *mesh, .Overrides = overrides, .PresentedWith = root },
                           poseAt, ZoneLightmapIndices{}, target);
        if (const SkinnedMeshComponent* mesh = skinned ? world.TryGet<SkinnedMeshComponent>(entity) : nullptr)
        {
            PoseRegistration registration;
            EmitSkinnedMesh(world,
                            MeshRow<SkinnedMeshComponent>{
                                .Entity = entity, .Mesh = *mesh, .Overrides = overrides, .PresentedWith = root },
                            poseAt, interpolationAlpha, skinnedPoses, target, registration);
        }
    }
}

// Each half the partitions hold: the near one where the mesh is, the far one carried
// through the link, sampling probes rather than the far zone's baked lighting.
void RenderExtractionSystem::EmitStraddlingMeshes(const World& world, const StoragePartitionSet& partitions,
                                                  const StraddlingMeshTable& straddling, const ViewTarget& target,
                                                  double interpolationAlpha, SkinnedPoseFrameData* skinnedPoses)
{
    const bool skinned = target.Caches.SkinnedMeshes != nullptr && world.IsRegistered<SkinnedMeshComponent>();
    for (const StraddlingMesh& entry : straddling.Entries())
    {
        const bool near = partitions.Contains(entry.NearPartition);
        const bool far = partitions.Contains(entry.FarPartition);
        if (!near && !far)
            continue;
        const MeshOverrides* overrides = world.TryGetIfRegistered<MeshOverrides>(entry.Entity);
        const PresentedWith* presentedWith = world.TryGetIfRegistered<PresentedWith>(entry.Entity);
        const EntityId root = presentedWith != nullptr ? presentedWith->Root : EntityId{};
        const auto nearPose = [&] { return entry.Pose; };
        const auto farPose = [&] { return entry.CarriedPose; };
        if (const StaticMeshComponent* mesh = world.TryGetIfRegistered<StaticMeshComponent>(entry.Entity))
        {
            const MeshRow<StaticMeshComponent> row{
                .Entity = entry.Entity, .Mesh = *mesh, .Overrides = overrides, .PresentedWith = root };
            if (near)
                EmitStaticMesh(row, nearPose, LookupZoneLightmap(LightmapTable, entry.StoredIn), target,
                               entry.NearPlane);
            if (far)
                EmitStaticMesh(row.CarriedAs(entry.Carried), farPose, ZoneLightmapIndices{}, target,
                               entry.FarPlane);
        }
        if (const SkinnedMeshComponent* mesh = skinned ? world.TryGet<SkinnedMeshComponent>(entry.Entity) : nullptr)
        {
            const MeshRow<SkinnedMeshComponent> row{
                .Entity = entry.Entity, .Mesh = *mesh, .Overrides = overrides, .PresentedWith = root };
            PoseRegistration registration;
            if (near)
                EmitSkinnedMesh(world, row, nearPose, interpolationAlpha, skinnedPoses, target, registration,
                                entry.NearPlane);
            if (far)
                EmitSkinnedMesh(world, row.CarriedAs(entry.Carried), farPose, interpolationAlpha, skinnedPoses,
                                target, registration, entry.FarPlane);
        }
    }
}

std::uint32_t RenderExtractionSystem::RegisterSkinnedPose(
    const RenderExtractCaches& caches, const SkinnedMeshPose& pose,
    const SkinnedMeshComponent& renderer, EntityId entity, double poseAlpha,
    SkinnedPoseFrameData& skinnedPoses)
{
    const SkinnedMeshCache& skinnedMeshes = *caches.SkinnedMeshes;

    // One slot per entity (every section shares it). Without a rig pose the
    // palette stays the bind identity, which reproduces the rest bytes exactly.
    const MeshSkinning* skinning = skinnedMeshes.GetSkinning(renderer.Mesh);
    if (skinning == nullptr || skinning->JointCount == 0)
        return UINT32_MAX;
    const RenderEntityKey key{ .Entity = entity };
    if (const std::uint32_t posed = skinnedPoses.FindInstance(key); posed != UINT32_MAX)
        return posed;

    const std::uint32_t poseSlot = skinnedPoses.AppendInstance(renderer.Mesh, key, skinning->JointCount);
    switch (pose.Match)
    {
    case SkinnedPoseMatch::Unposed:
        break;
    case SkinnedPoseMatch::OtherSkeleton:
        if (Log != nullptr && WarnedOtherSkeleton.insert(entity).second)
            Log->Warn("Entity {}:{} draws its skinned mesh '{}' at bind: its animation rig poses skeleton '{}', "
                      "and the mesh skins '{}'.",
                      entity.Index, entity.Generation, skinnedMeshes.GetName(renderer.Mesh),
                      caches.Skeletons->GetName(pose.Slot->Skeleton),
                      caches.Skeletons->GetName(skinnedMeshes.GetSkeletonHandle(renderer.Mesh)));
        break;
    case SkinnedPoseMatch::Posed:
        BuildSkinningPalette(*pose.Skeleton, pose.Slot->PresentedModel(*pose.Skeleton, static_cast<float>(poseAlpha)),
                             PaletteScratch);
        std::copy(PaletteScratch.begin(), PaletteScratch.end(),
                  skinnedPoses.Palettes.begin() + skinnedPoses.Instances[poseSlot].PaletteOffset);
        break;
    }
    return poseSlot;
}
