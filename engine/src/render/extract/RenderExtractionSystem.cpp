#include <render/extract/RenderExtractionSystem.h>

#include <render/MeshOverrides.h>
#include <render/PresentedWith.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>

#include <anim/AnimPosePool.h>
#include <anim/AnimPoseState.h>
#include <anim/SkinningPalette.h>

#include <world/transform/TransformHistory.h>

#include <assets/texture/TextureCache.h>
#include <render/MeshDrawInstance.h>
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

template <typename T>
const T* ComponentIfRegistered(const World& world, EntityId entity)
{
    return world.IsRegistered<T>() ? world.TryGet<T>(entity) : nullptr;
}

// Where a chunk walk would draw the entity: between ticks when it keeps a history.
std::optional<Transform3f> PresentedPose(const World& world, EntityId entity, double interpolationAlpha)
{
    if (const WorldTransformHistory* history = ComponentIfRegistered<WorldTransformHistory>(world, entity))
        return ResolvePresentationPose(*history, interpolationAlpha);
    if (const WorldTransform* transform = world.TryGet<WorldTransform>(entity))
        return transform->Value;
    return std::nullopt;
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
    const StaticMeshCache& meshes,
    const MaterialCache& materials,
    const MaterialSetCache& materialSets,
    const CameraRenderData& camera,
    RenderQueue& queue,
    const TextureCache* textures,
    double interpolationAlpha)
{
    Extract(world, partitions,
            RenderExtractCaches{ meshes, materials, materialSets, textures },
            camera, queue, interpolationAlpha);
}

void RenderExtractionSystem::Extract(
    const World& world,
    const StoragePartitionSet& partitions,
    const RenderExtractCaches& caches,
    const CameraRenderData& camera,
    RenderQueue& queue,
    double interpolationAlpha,
    SkinnedPoseFrameData* skinnedPoses,
    OutlineFrame* outlines)
{
    if (!world.IsRegistered<WorldTransform>()
        || !world.IsRegistered<StaticMeshComponent>())
    {
        return;
    }

    ResolveLightmaps(world, partitions, caches.Textures);

    const bool skinnedRegistered = world.IsRegistered<SkinnedMeshComponent>();
    EnsureQueries(world, skinnedRegistered);

    const ViewTarget target{ .Caches = caches, .Camera = camera, .Queue = queue, .Outlines = outlines };
    EmitStaticMeshes(partitions, target, interpolationAlpha);
    if (caches.SkinnedMeshes != nullptr && skinnedRegistered)
        EmitSkinnedMeshes(world, partitions, target, interpolationAlpha, skinnedPoses);
    EmitDisplacedMeshes(world, partitions, target, interpolationAlpha, skinnedPoses);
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

void RenderExtractionSystem::EnsureQueries(const World& world,
                                           bool skinnedRegistered)
{
    if (LastWorld == &world && CachedQuery.has_value())
        return;
    CachedQuery.emplace(world);
    CachedInterpolatedQuery.emplace(world);
    CachedSkinnedQuery.reset();
    CachedSkinnedInterpolatedQuery.reset();
    if (skinnedRegistered)
    {
        CachedSkinnedQuery.emplace(world);
        CachedSkinnedInterpolatedQuery.emplace(world);
    }
    LastWorld = &world;
}


void RenderExtractionSystem::EmitStaticMesh(const MeshRow<StaticMeshComponent>& row, ZoneLightmapIndices lightmap,
                                            const ViewTarget& target)
{
    const StaticMeshComponent& renderer = row.Mesh;
    if (!renderer.Visible || target.Camera.Excludes(row.Entity, row.PresentedWith))
        return;

    const RenderExtractCaches& caches = target.Caches;
    const GpuStaticMesh* mesh = caches.Meshes.Get(renderer.Mesh);
    const std::vector<MaterialHandle>* authored = caches.MaterialSets.Get(renderer.Materials);
    if (mesh == nullptr || authored == nullptr || authored->empty())
        return;
    const EffectiveMeshDraw drawn = ApplyMeshOverrides(row.Overrides, renderer.Materials, renderer.SectionMask,
                                                       *mesh, authored->size());
    const std::vector<MaterialHandle>* sectionMaterials =
        drawn.Materials == renderer.Materials ? authored : caches.MaterialSets.Get(drawn.Materials);
    if (sectionMaterials == nullptr || sectionMaterials->empty())
        return;

    const Mat4 worldMatrix = row.Pose.ToMat4();
    const Aabb3d worldBounds = TransformAabb(mesh->LocalBounds, worldMatrix);
    if (!target.Camera.ViewFrustum.IntersectsAabb(worldBounds))
        return;

    const Vec4 cameraSpaceCenter =
        target.Camera.View * Vec4(worldBounds.Center().X, worldBounds.Center().Y, worldBounds.Center().Z, 1.0f);

    MeshDrawInstance instance;
    instance.Mesh = renderer.Mesh;
    instance.WorldMatrix = worldMatrix;
    instance.WorldBounds = worldBounds;
    instance.SectionMask = drawn.SectionMask;
    instance.CameraDepth = -cameraSpaceCenter.Z;
    instance.LightmapTextureIndex = lightmap.Lightmap;
    instance.AoTextureIndex = lightmap.Ao;
    instance.LightmapScaleBias = renderer.LightmapScaleBias;
    EmitMeshSections(instance, *mesh, *sectionMaterials, caches.Materials, target.Queue);
    if (target.Outlines != nullptr)
        if (RenderQueue* mask = target.Outlines->QueueFor(row.Entity))
            EmitMeshSections(instance, *mesh, *sectionMaterials, caches.Materials, *mask);
}

void RenderExtractionSystem::EmitStaticMeshes(const StoragePartitionSet& partitions, const ViewTarget& target,
                                              double interpolationAlpha)
{
    // Whether an entity carries pose history is an archetype property, so the
    // two paths are separate chunk walks rather than a per-entity branch.
    const auto emitChunk = [&](auto& view, auto&& poseAt)
    {
        const auto renderers = view.template Read<StaticMeshComponent>();
        const auto overrides = view.template TryRead<MeshOverrides>();
        const auto presentedWith = view.template TryRead<PresentedWith>();
        const ZoneLightmapIndices lightmap = LookupZoneLightmap(LightmapTable, view.Partition());
        for (uint32_t i = 0; i < view.Count(); ++i)
            EmitStaticMesh(MeshRow<StaticMeshComponent>{
                               .Entity = view.Entity(i),
                               .Mesh = renderers[i],
                               .Overrides = overrides.empty() ? nullptr : &overrides[i],
                               .PresentedWith = presentedWith.empty() ? EntityId{} : presentedWith[i].Root,
                               .Pose = poseAt(i) },
                           lightmap, target);
    };

    CachedQuery->ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto transforms = view.template Read<WorldTransform>();
        emitChunk(view, [&](uint32_t i) -> const Transform3f& { return transforms[i].Value; });
    });

    CachedInterpolatedQuery->ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto histories = view.template Read<WorldTransformHistory>();
        emitChunk(view, [&](uint32_t i) {
            return ResolvePresentationPose(histories[i], interpolationAlpha);
        });
    });
}

// Skinned instances, drawn at rest until a pose source exists: the entry's
// rest geometry is a GpuStaticMesh like any other, so the expansion is the
// same -- only the residency it resolves through differs. No lightmap and
// no atlas stamp: a skinned mesh is the canonical movable non-receiver.
void RenderExtractionSystem::EmitSkinnedMesh(const World& world, const MeshRow<SkinnedMeshComponent>& row,
                                             double poseAlpha, SkinnedPoseFrameData* skinnedPoses,
                                             const ViewTarget& target)
{
    const SkinnedMeshComponent& renderer = row.Mesh;
    if (!renderer.Visible || target.Camera.Excludes(row.Entity, row.PresentedWith))
        return;

    const RenderExtractCaches& caches = target.Caches;
    const GpuStaticMesh* mesh = caches.SkinnedMeshes->Get(renderer.Mesh);
    const std::vector<MaterialHandle>* authored = caches.MaterialSets.Get(renderer.Materials);
    if (mesh == nullptr || authored == nullptr || authored->empty())
        return;
    const EffectiveMeshDraw drawn = ApplyMeshOverrides(row.Overrides, renderer.Materials, renderer.SectionMask,
                                                       *mesh, authored->size());
    const std::vector<MaterialHandle>* sectionMaterials =
        drawn.Materials == renderer.Materials ? authored : caches.MaterialSets.Get(drawn.Materials);
    if (sectionMaterials == nullptr || sectionMaterials->empty())
        return;

    const Mat4 worldMatrix = row.Pose.ToMat4();
    const Aabb3d worldBounds = TransformAabb(mesh->LocalBounds, worldMatrix);
    if (!target.Camera.ViewFrustum.IntersectsAabb(worldBounds))
        return;

    const Vec4 cameraSpaceCenter =
        target.Camera.View * Vec4(worldBounds.Center().X, worldBounds.Center().Y, worldBounds.Center().Z, 1.0f);

    std::uint32_t poseSlot = UINT32_MAX;
    if (skinnedPoses != nullptr)
    {
        // The view that registers an instance ranks it by its own depth;
        // a later view finding it keeps that rank.
        const std::size_t registered = skinnedPoses->Instances.size();
        poseSlot = RegisterSkinnedPose(world, caches, renderer, row.Entity, poseAlpha, *skinnedPoses);
        if (poseSlot != UINT32_MAX && poseSlot >= registered)
            skinnedPoses->Instances[poseSlot].CameraDepth = -cameraSpaceCenter.Z;
    }

    MeshDrawInstance instance;
    instance.SkinnedMesh = renderer.Mesh;
    instance.WorldMatrix = worldMatrix;
    instance.WorldBounds = worldBounds;
    instance.SectionMask = drawn.SectionMask;
    instance.CameraDepth = -cameraSpaceCenter.Z;
    instance.PoseSlot = poseSlot;
    EmitMeshSections(instance, *mesh, *sectionMaterials, caches.Materials, target.Queue);
    if (target.Outlines != nullptr)
        if (RenderQueue* mask = target.Outlines->QueueFor(row.Entity))
        {
            // The composite is scissored to these bounds, so they have to hold the pose.
            MeshDrawInstance outlined = instance;
            if (poseSlot != UINT32_MAX && skinnedPoses != nullptr)
            {
                const SkinnedPoseInstance& pose = skinnedPoses->Instances[poseSlot];
                outlined.WorldBounds = PosedWorldBounds(
                    mesh->LocalBounds, worldMatrix,
                    std::span<const Mat4>(skinnedPoses->Palettes).subspan(pose.PaletteOffset, pose.JointCount));
            }
            EmitMeshSections(outlined, *mesh, *sectionMaterials, caches.Materials, *mask);
        }
}

void RenderExtractionSystem::EmitSkinnedMeshes(const World& world, const StoragePartitionSet& partitions,
                                               const ViewTarget& target, double interpolationAlpha,
                                               SkinnedPoseFrameData* skinnedPoses)
{
    const auto emitSkinnedChunk = [&](auto& view, auto&& poseAt)
    {
        const auto renderers = view.template Read<SkinnedMeshComponent>();
        const auto overrides = view.template TryRead<MeshOverrides>();
        const auto presentedWith = view.template TryRead<PresentedWith>();
        for (uint32_t i = 0; i < view.Count(); ++i)
            EmitSkinnedMesh(world,
                            MeshRow<SkinnedMeshComponent>{
                                .Entity = view.Entity(i),
                                .Mesh = renderers[i],
                                .Overrides = overrides.empty() ? nullptr : &overrides[i],
                                .PresentedWith = presentedWith.empty() ? EntityId{} : presentedWith[i].Root,
                                .Pose = poseAt(i) },
                            interpolationAlpha, skinnedPoses, target);
    };

    CachedSkinnedQuery->ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto transforms = view.template Read<WorldTransform>();
        // Placed where the last tick or presentation propagation left it. Its
        // pose is still the fixed tick's, so it is drawn between the last two
        // ticks like every other pose: a camera's child animates smoothly.
        emitSkinnedChunk(view, [&](uint32_t i) -> const Transform3f& { return transforms[i].Value; });
    });

    CachedSkinnedInterpolatedQuery->ForEachChunkIn(partitions, [&](auto& view)
    {
        const auto histories = view.template Read<WorldTransformHistory>();
        emitSkinnedChunk(view, [&](uint32_t i) {
            return ResolvePresentationPose(histories[i], interpolationAlpha);
        });
    });
}

// What stands in these partitions' zones from another zone's storage, one
// lookup each. It has moved, so it samples no baked lighting.
void RenderExtractionSystem::EmitDisplacedMeshes(const World& world, const StoragePartitionSet& partitions,
                                                 const ViewTarget& target, double interpolationAlpha,
                                                 SkinnedPoseFrameData* skinnedPoses)
{
    CollectDisplacedInto(world, partitions, Displaced);
    if (Displaced.empty())
        return;
    const bool skinned = target.Caches.SkinnedMeshes != nullptr && world.IsRegistered<SkinnedMeshComponent>();
    for (const EntityId entity : Displaced)
    {
        const std::optional<Transform3f> pose = PresentedPose(world, entity, interpolationAlpha);
        if (!pose.has_value())
            continue;
        const MeshOverrides* overrides = ComponentIfRegistered<MeshOverrides>(world, entity);
        const PresentedWith* presentedWith = ComponentIfRegistered<PresentedWith>(world, entity);
        const EntityId root = presentedWith != nullptr ? presentedWith->Root : EntityId{};
        if (const StaticMeshComponent* mesh = world.TryGet<StaticMeshComponent>(entity))
            EmitStaticMesh(MeshRow<StaticMeshComponent>{ .Entity = entity,
                                                         .Mesh = *mesh,
                                                         .Overrides = overrides,
                                                         .PresentedWith = root,
                                                         .Pose = *pose },
                           ZoneLightmapIndices{}, target);
        if (const SkinnedMeshComponent* mesh = skinned ? world.TryGet<SkinnedMeshComponent>(entity) : nullptr)
            EmitSkinnedMesh(world,
                            MeshRow<SkinnedMeshComponent>{ .Entity = entity,
                                                           .Mesh = *mesh,
                                                           .Overrides = overrides,
                                                           .PresentedWith = root,
                                                           .Pose = *pose },
                            interpolationAlpha, skinnedPoses, target);
    }
}

std::uint32_t RenderExtractionSystem::RegisterSkinnedPose(
    const World& world, const RenderExtractCaches& caches,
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
    const std::uint32_t paletteOffset =
        skinnedPoses.Instances[poseSlot].PaletteOffset;

    const SkeletonHandle skeletonHandle = skinnedMeshes.GetSkeletonHandle(renderer.Mesh);
    const SkeletonData* skeleton =
        caches.Skeletons != nullptr ? caches.Skeletons->Get(skeletonHandle) : nullptr;
    if (skeleton == nullptr || skeleton->Joints.size() != skinning->JointCount)
        return poseSlot;

    // A rig's pose was made on the fixed tick by the pose pass; this copies
    // it, between the last two ticks by the same share the entity's transform
    // is drawn at, and never evaluates animation.
    const AnimPosePool* pool = world.TryGetResource<AnimPosePool>();
    const AnimPoseState* posed =
        pool != nullptr && world.IsRegistered<AnimPoseState>() ? world.TryGet<AnimPoseState>(entity) : nullptr;
    const AnimPosePool::Slot* slot = posed != nullptr ? pool->Find(posed->Slot, entity) : nullptr;
    switch (MatchSkinnedPose(slot, skeletonHandle, skeleton->Joints.size()))
    {
    case SkinnedPoseMatch::Unposed:
        break;
    case SkinnedPoseMatch::OtherSkeleton:
        if (Log != nullptr && WarnedOtherSkeleton.insert(entity).second)
            Log->Warn("Entity {}:{} draws its skinned mesh '{}' at bind: its animation rig poses skeleton '{}', "
                      "and the mesh skins '{}'.",
                      entity.Index, entity.Generation, skinnedMeshes.GetName(renderer.Mesh),
                      caches.Skeletons->GetName(slot->Skeleton), caches.Skeletons->GetName(skeletonHandle));
        break;
    case SkinnedPoseMatch::Posed:
    {
        const std::span<const Mat4> model = slot->PresentedModel(*skeleton, static_cast<float>(poseAlpha));
        BuildSkinningPalette(*skeleton, model, PaletteScratch);
        std::copy(PaletteScratch.begin(), PaletteScratch.end(), skinnedPoses.Palettes.begin() + paletteOffset);
        break;
    }
    }
    return poseSlot;
}

SkinnedPoseMatch MatchSkinnedPose(const AnimPosePool::Slot* pose, SkeletonHandle meshSkeleton, std::size_t meshJoints)
{
    if (pose == nullptr || !pose->HasCurrent)
        return SkinnedPoseMatch::Unposed;
    return pose->Skeleton == meshSkeleton && pose->Current.size() == meshJoints ? SkinnedPoseMatch::Posed
                                                                                 : SkinnedPoseMatch::OtherSkeleton;
}
