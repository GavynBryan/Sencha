#include <render/extract/ShadowCasterExtractionSystem.h>

#include <render/MeshOverrides.h>
#include <render/extract/ExtractedPose.h>
#include <render/extract/StraddlingMeshes.h>

#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <core/hash/Fnv1a.h>
#include <math/geometry/3d/AabbTransform.h>
#include <render/RenderEntityKey.h>
#include <render/SectionMaterial.h>

ShadowCasterGatherResult AppendShadowCasterSections(
    StaticMeshHandle meshHandle,
    const GpuStaticMesh& mesh,
    std::span<const MaterialHandle> sectionMaterials,
    const MaterialCache& materials,
    std::uint32_t sectionMask,
    const Mat4& worldMatrix,
    const Aabb3d& worldBounds,
    ShadowCasterSet& casters,
    std::optional<Plane> clipPlane)
{
    ShadowCasterGatherResult result;
    result.MaterialStateHash = kFnv1aOffsetBasis;
    result.WorldBounds = worldBounds;
    result.ClipPlane = clipPlane;
    if (sectionMaterials.empty())
        return result;

    for (std::uint32_t sectionIndex = 0;
         sectionIndex < static_cast<std::uint32_t>(mesh.Sections.size());
         ++sectionIndex)
    {
        if ((sectionMask & (1u << sectionIndex)) == 0)
            continue;

        const MaterialHandle materialHandle =
            ResolveSectionMaterial(mesh, sectionIndex, sectionMaterials);
        const Material* material = materials.Get(materialHandle);
        if (material == nullptr)
            continue;

        // Every resolvable masked section feeds the hash, so a section whose
        // material stops or starts casting reads as a state change even
        // before the mask difference is considered.
        HashFnv1aByte(result.MaterialStateHash, static_cast<std::uint8_t>(sectionIndex));
        HashFnv1aByte(result.MaterialStateHash, CastsShadow(*material) ? 1u : 0u);
        HashFnv1aByte(result.MaterialStateHash, material->DoubleSided ? 1u : 0u);

        if (!CastsShadow(*material))
            continue;

        result.EffectiveSectionMask |= 1u << sectionIndex;
        casters.ClippedItems = casters.ClippedItems || clipPlane.has_value();
        casters.Items.push_back(ShadowCasterItem{
            .Mesh = meshHandle,
            .Material = materialHandle,
            .SectionIndex = sectionIndex,
            .WorldMatrix = worldMatrix,
            .WorldBounds = worldBounds,
            .DoubleSided = material->DoubleSided,
            .ClipPlane = clipPlane,
        });
    }
    return result;
}

ShadowCasterGatherResult AppendShadowCasters(
    const StaticMeshComponent& renderer,
    const GpuStaticMesh& mesh,
    std::span<const MaterialHandle> sectionMaterials,
    const MaterialCache& materials,
    const Mat4& worldMatrix,
    ShadowCasterSet& casters)
{
    if (!renderer.Visible || !renderer.CastShadows)
        return {};

    return AppendShadowCasterSections(renderer.Mesh, mesh, sectionMaterials, materials,
                                      renderer.SectionMask, worldMatrix,
                                      TransformAabb(mesh.LocalBounds, worldMatrix),
                                      casters);
}


void AppendShadowCasterRecord(ShadowCasterSet& casters,
                              RenderEntityKey key,
                              StaticMeshHandle mesh,
                              MaterialSetHandle materials,
                              const ShadowCasterGatherResult& gathered)
{
    casters.Records.push_back(ShadowCasterRecord{
        .Key = key,
        .State = ShadowCasterState{
            .WorldBounds = QuantizeShadowCasterBounds(gathered.WorldBounds),
            .Mesh = mesh,
            .Materials = materials,
            .EffectiveShadowSectionMask = gathered.EffectiveSectionMask,
            .ShadowMaterialStateHash = gathered.MaterialStateHash,
            .ClipPlane = gathered.ClipPlane,
        },
    });
}

void ShadowCasterExtractionSystem::Extract(
    const World& world,
    const StoragePartitionSet& partitions,
    const StaticMeshCache& meshes,
    const MaterialCache& materials,
    const MaterialSetCache& materialSets,
    ShadowCasterSet& casters,
    bool emitRecords,
    double interpolationAlpha,
    const StraddlingMeshTable* straddling)
{
    casters.Reset();

    if (!world.IsRegistered<WorldTransform>()
        || !world.IsRegistered<StaticMeshComponent>())
    {
        return;
    }

    if (LastWorld != &world || !CachedQuery.has_value())
    {
        CachedQuery.emplace(world);
        CachedInterpolatedQuery.emplace(world);
        LastWorld = &world;
    }

    casters.LinksActive = straddling != nullptr && straddling->LinksActive();
    CollectDisplacedInto(world, partitions, Displaced);
    if (straddling != nullptr && !straddling->Empty())
        straddling->WithholdFrom(Displaced);

    // Casters must use the same pose their mesh renders at, or a shadow
    // separates from the object dropping it.
    const auto gather = [&](EntityId entity, const StaticMeshComponent& renderer, const MeshOverrides* overrides,
                            auto&& poseAt, RenderEntityKey key = {}, const std::optional<Plane>& clipPlane = {})
    {
        if (!renderer.Visible || !renderer.CastShadows)
            return;

        const GpuStaticMesh* mesh = meshes.Get(renderer.Mesh);
        const std::vector<MaterialHandle>* authored = materialSets.Get(renderer.Materials);
        if (mesh == nullptr || authored == nullptr)
            return;
        const EffectiveMeshDraw drawn =
            ApplyMeshOverrides(overrides, renderer.Materials, renderer.SectionMask, *mesh, authored->size());
        const std::vector<MaterialHandle>* sectionMaterials =
            drawn.Materials == renderer.Materials ? authored : materialSets.Get(drawn.Materials);
        if (sectionMaterials == nullptr)
            return;

        const Mat4 worldMatrix = poseAt().ToMat4();
        const ShadowCasterGatherResult gathered = AppendShadowCasterSections(
            renderer.Mesh, *mesh, *sectionMaterials, materials, drawn.SectionMask, worldMatrix,
            TransformAabb(mesh->LocalBounds, worldMatrix), casters, clipPlane);
        if (gathered.EffectiveSectionMask == 0 || !emitRecords)
            return;

        key.Entity = entity;
        AppendShadowCasterRecord(casters, key, renderer.Mesh, drawn.Materials, gathered);
    };

    const auto emitChunk = [&](auto& view, auto&& poseAt)
    {
        const auto renderers = view.template Read<StaticMeshComponent>();
        const auto overrides = view.template TryRead<MeshOverrides>();
        Displaced.ForEachRowDrawn(view, [&](uint32_t i) {
            gather(view.Entity(i), renderers[i], overrides.empty() ? nullptr : &overrides[i],
                   [&] { return poseAt(i); });
        });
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

    for (const EntityId entity : Displaced.Standing)
    {
        const WorldTransform* transform = world.TryGetIfRegistered<WorldTransform>(entity);
        const StaticMeshComponent* renderer = world.TryGet<StaticMeshComponent>(entity);
        if (transform == nullptr || renderer == nullptr)
            continue;
        gather(entity, *renderer, world.TryGetIfRegistered<MeshOverrides>(entity),
               [&] { return ExtractedPoseOf(world, entity, *transform, interpolationAlpha); });
    }

    if (straddling == nullptr)
        return;
    for (const StraddlingMesh& entry : straddling->Entries())
    {
        const StaticMeshComponent* renderer = world.TryGetIfRegistered<StaticMeshComponent>(entry.Entity);
        if (renderer == nullptr)
            continue;
        const MeshOverrides* overrides = world.TryGetIfRegistered<MeshOverrides>(entry.Entity);
        if (partitions.Contains(entry.NearPartition))
            gather(entry.Entity, *renderer, overrides, [&] { return entry.Pose; }, RenderEntityKey{},
                   entry.NearPlane);
        if (partitions.Contains(entry.FarPartition))
            gather(entry.Entity, *renderer, overrides, [&] { return entry.CarriedPose; },
                   RenderEntityKey{ .Scope = kCarriedHalfCasterScope, .Entity = {} }, entry.FarPlane);
    }
}
