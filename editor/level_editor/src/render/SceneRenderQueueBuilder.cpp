#include "SceneRenderQueueBuilder.h"

#include <render/outline/OutlineFrame.h>
#include "EditorRenderEntityKey.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/RecordedMesh.h"
#include "render/EditorLightGather.h"

#include <physics/MovedByPhysics.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <core/hash/Fnv1a.h>
#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <math/geometry/3d/AabbTransform.h>
#include <assets/texture/TextureCache.h>
#include <render/MaterialSetCache.h>
#include <render/MeshDrawInstance.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/IrradianceVolumeComponent.h>
#include <render/PointLightComponent.h>
#include <render/extract/ShadowCasterExtractionSystem.h>
#include <render/SpotLightComponent.h>
#include <render/RenderEntityKey.h>
#include <render/StaticMeshComponent.h>
#include <render/ZoneLightmapComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/registry/Registry.h>
#include <world/registry/SceneRegistryInitialization.h>
#include <world/scene/SmapFormat.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/serialization/SceneSerializer.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformPropagation.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include "document/DocumentSerialization.h"

namespace
{
    std::uint64_t HashOfDecals(std::span<const DecalPlacement> decals)
    {
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (const DecalPlacement& decal : decals)
        {
            HashFnv1aValue(hash, decal.Material.ToToken());
            HashFnv1aValue(hash, decal.Box);
            HashFnv1aValue(hash, decal.Order);
            HashFnv1aValue(hash, decal.OnlyOnMesh);
            HashFnv1aValue(hash, decal.MovedByPhysics);
        }
        return hash;
    }
}

SceneRenderQueueBuilder::SceneRenderQueueBuilder(AssetSystem& assets,
                                                 BrushBakeCache& bakes,
                                                 StaticMeshCache& meshes,
                                                 MaterialCache& materials,
                                                 MaterialSetCache& materialSets,
                                                 LoggingProvider& logging,
                                                 TextureCache* textures,
                                                 SkinnedMeshCache* skinnedMeshes)
    : Assets(assets)
    , Bakes(bakes)
    , Meshes(meshes)
    , Materials(materials)
    , MaterialSets(materialSets)
    , Textures(textures)
    , SkinnedMeshes(skinnedMeshes)
    , Logging(logging)
    , Log(logging.GetLogger<SceneRenderQueueBuilder>())
    , FluidSurfaces(bakes)
    , Decals(bakes, meshes, materials)
    , NextDecal(assets)
{
}

SceneRenderQueueBuilder::~SceneRenderQueueBuilder() = default;

void SceneRenderQueueBuilder::Build(const EditorDocument& document, OutlineFrame* outlines,
                                    const PendingPlacement* pending)
{
    const EditorScene& scene = document.GetScene();
    const bool changed = Draws.Refresh(scene, Bakes, document.GetDefaultMaterial());
    const bool surfacesChanged = FluidSurfaces.Refresh(scene, document.GetDefaultMaterial());
    const bool brushesChanged = changed || surfacesChanged || EmittedVersion != Draws.Version();
    std::vector<DecalPlacement> decals = VisibleDecalsOf(document);
    const std::uint64_t decalsHash = HashOfDecals(decals); // of the document, so without the pending one
    if (brushesChanged)
        RebuildBrushCasters(document);
    if (CompiledViewShowing())
    {
        // The cooked snapshot replaces both solid queues: cells carry the
        // atlas, and placements carry their cooked scale/bias. Live geometry
        // still feeds the shadow casters below (it is the same geometry).
        EmitPreviewQueue();
        EmittedVersion.reset(); // the brush queue must be re-emitted once the preview ends
        PlacedMeshes.Reset();
        PlacedMeshes.Sort();
    }
    else
    {
        BuildMeshQueue(document, outlines);
        NextDecal.AddTo(decals, pending, document);
        const bool brushDecalsChanged = Decals.Refresh(decals, Draws, ShownMeshes);
        Decals.EmitOnPlacedMeshes(PlacedMeshes);
        PlacedMeshes.Sort();
        if (brushesChanged || brushDecalsChanged)
            EmitBrushQueue();
        EmittedVersion = Draws.Version();
    }
    BuildLights(document);
    BuildShadowCasters(document);

    // Probe volumes are cook inputs (they select the .sprobe lattice), so
    // editing one restales the badge like a brush or light edit does. No
    // visibility filter: the cook bakes hidden volumes too.
    uint64_t probeVolumesHash = kFnv1aOffsetBasis;
    const World& world = scene.GetRegistry().Components;
    if (world.IsRegistered<IrradianceVolumeComponent>())
    {
        world.ForEachComponent<IrradianceVolumeComponent>(
            [&](EntityId entity, const IrradianceVolumeComponent& volume)
            {
                const Transform3f* transform = scene.TryGetWorldTransform(entity);
                if (transform == nullptr)
                    return;
                HashFnv1aValue(probeVolumesHash, transform->Position);
                HashFnv1aValue(probeVolumesHash, volume);
            });
    }

    CurrentDocHash = Draws.ContentDigest() ^ (LightsHash * 0x9E3779B97F4A7C15ull)
        ^ (probeVolumesHash * 0xC2B2AE3D27D4EB4Full)
        ^ (decalsHash * 0x165667B19E3779F9ull);
    PreviewStale = PreviewRegistry != nullptr && (PreviewUnverified || CurrentDocHash != PreviewDocHash);
}

void SceneRenderQueueBuilder::EmitBrushQueue()
{
    // Runs only when the retained draws changed; an unchanged frame keeps the sorted queue as is.
    Brushes.Reset();
    StillBrushesAreCurrent = false;
    VisitBrushDraws([&](bool, const auto&... draw) { EmitMeshSections(draw..., Materials, Brushes); });
    Decals.EmitOnBrushes(Brushes);
    Brushes.Sort();
}

SceneRenderQueueBuilder::StillView SceneRenderQueueBuilder::StillOnes()
{
    if (!StillBrushesAreCurrent)
        GatherStillBrushes();
    GatherStillMeshes();
    return StillView{ .Brushes = StillBrushes, .Placed = StillMeshes };
}

void SceneRenderQueueBuilder::GatherStillBrushes()
{
    StillBrushes.Clear();
    StillBrushesAreCurrent = true;
    if (CompiledViewShowing()) // whose brushes are cooked meshes
        return;
    VisitBrushDraws([&](bool visibleInGame, const auto&... draw) {
        if (visibleInGame)
            StillBrushes.Add(draw..., Materials);
    });
    Decals.AddOnBrushes(StillBrushes);
}

void SceneRenderQueueBuilder::GatherStillMeshes()
{
    StillMeshes.Clear();
    for (const ShownMesh& shown : ShownMeshes)
        if (const GpuStaticMesh* mesh = Meshes.Get(shown.Instance.Mesh);
            mesh != nullptr && shown.AffectsBakedLighting && !shown.MovedByPhysics)
            StillMeshes.Add(shown.Instance, *mesh, shown.SlotMaterials, Materials);
    if (!CompiledViewShowing()) // whose decals are cooked meshes
        Decals.AddOnStillMeshes(StillMeshes);
}

template <typename OnDraw>
void SceneRenderQueueBuilder::VisitBrushDraws(OnDraw&& onDraw) const
{
    for (const BrushDrawEntity& entity : Draws.Entities())
    {
        for (const BrushMeshRun& run : entity.Runs)
        {
            const BrushDrawMesh& drawMesh = entity.Meshes[run.MeshIndex];
            const GpuStaticMesh* mesh = Meshes.Get(drawMesh.Handle);
            if (mesh == nullptr || drawMesh.Role == BrushRole::Volume)
                continue;
            for (std::uint32_t i = 0; i < run.PlacementCount; ++i)
            {
                const BrushPlacement& placement = entity.Placements[run.FirstPlacement + i];
                MeshDrawInstance instance;
                instance.Mesh = drawMesh.Handle;
                instance.WorldMatrix = placement.World;
                instance.WorldBounds = placement.WorldBounds;
                onDraw(entity.VisibleInGame, instance, *mesh, drawMesh.SlotMaterials);
            }
        }
    }
    for (const FluidSurfaceDraws::Surface& surface : FluidSurfaces.Surfaces())
    {
        const GpuStaticMesh* mesh = Meshes.Get(surface.Baked.Handle);
        if (mesh == nullptr)
            continue;
        MeshDrawInstance instance;
        instance.Mesh = surface.Baked.Handle;
        instance.WorldMatrix = surface.World;
        instance.WorldBounds = surface.WorldBounds;
        onDraw(true, instance, *mesh, surface.Baked.SlotMaterials);
    }
}

void SceneRenderQueueBuilder::RebuildBrushCasters(const EditorDocument& document)
{
    // Every piece casts on its own: one item set per placement of a baked
    // mesh, at that placement's world matrix. The diff record is per brush
    // entity and is only the invalidation unit: its bounds are the union of
    // the entity's pieces, its mask their OR, and its state hash folds every
    // piece's mesh handle and material state, so a rebake of any one distinct
    // mesh or a placement change reads as a change over that entity's extent.
    BrushCasters.Reset();
    const Registry& registry = document.GetScene().GetRegistry();
    for (const BrushDrawEntity& entity : Draws.Entities())
    {
        ShadowCasterGatherResult folded;
        StaticMeshHandle firstMesh;
        for (const BrushMeshRun& run : entity.Runs)
        {
            const BrushDrawMesh& drawMesh = entity.Meshes[run.MeshIndex];
            const GpuStaticMesh* mesh = Meshes.Get(drawMesh.Handle);
            if (mesh == nullptr || drawMesh.Role == BrushRole::Volume)
                continue;
            for (std::uint32_t i = 0; i < run.PlacementCount; ++i)
            {
                const BrushPlacement& placement = entity.Placements[run.FirstPlacement + i];
                const ShadowCasterGatherResult gathered = AppendShadowCasterSections(
                    drawMesh.Handle, *mesh, drawMesh.SlotMaterials, Materials,
                    ~0u, placement.World, placement.WorldBounds, BrushCasters);
                if (gathered.EffectiveSectionMask == 0)
                    continue;
                if (!firstMesh.IsValid())
                    firstMesh = drawMesh.Handle;
                folded.EffectiveSectionMask |= gathered.EffectiveSectionMask;
                HashFnv1aValue(folded.MaterialStateHash, gathered.MaterialStateHash);
                HashFnv1aValue(folded.MaterialStateHash, drawMesh.Handle.ToToken());
                folded.WorldBounds.ExpandToInclude(gathered.WorldBounds);
            }
        }
        if (folded.EffectiveSectionMask == 0)
            continue;
        // Cooked brush cells carry their materials in the mesh, not a set.
        AppendShadowCasterRecord(BrushCasters, MakeRenderEntityKey(registry, entity.Key.Entity),
                                 firstMesh, MaterialSetHandle{}, folded);
    }
}

std::optional<SceneRenderQueueBuilder::ResolvedMesh> SceneRenderQueueBuilder::Resolve(
    const StaticMeshComponent& renderer, const Transform3f& toWorld) const
{
    MeshDrawInstance instance;
    instance.Mesh = renderer.Mesh;
    instance.SectionMask = renderer.Visible ? renderer.SectionMask : 0;
    instance.DecalOrder = renderer.DecalOrder;
    return Place(instance, Meshes.Get(renderer.Mesh), renderer.Materials, toWorld);
}

std::optional<SceneRenderQueueBuilder::ResolvedMesh> SceneRenderQueueBuilder::Resolve(
    const SkinnedMeshComponent& renderer, const Transform3f& toWorld) const
{
    MeshDrawInstance instance;
    instance.SkinnedMesh = renderer.Mesh;
    instance.SectionMask = renderer.Visible ? renderer.SectionMask : 0;
    return Place(instance, SkinnedMeshes != nullptr ? SkinnedMeshes->Get(renderer.Mesh) : nullptr, renderer.Materials,
                 toWorld);
}

std::optional<SceneRenderQueueBuilder::ResolvedMesh> SceneRenderQueueBuilder::Place(
    MeshDrawInstance instance, const GpuStaticMesh* mesh, MaterialSetHandle materials, const Transform3f& toWorld) const
{
    const std::vector<MaterialHandle>* slotMaterials = MaterialSets.Get(materials);
    if (instance.SectionMask == 0 || mesh == nullptr || slotMaterials == nullptr || slotMaterials->empty())
        return std::nullopt;
    instance.WorldMatrix = toWorld.ToMat4();
    instance.WorldBounds = TransformAabb(mesh->LocalBounds, instance.WorldMatrix);
    return ResolvedMesh{ .Instance = instance, .Mesh = mesh, .SlotMaterials = *slotMaterials };
}

ShownMesh SceneRenderQueueBuilder::ShownAs(const World& world, EntityId entity, const StaticMeshComponent& renderer,
                                           const Transform3f& toWorld, const ResolvedMesh& drawn)
{
    return ShownMesh{ .Entity = entity,
                      .Instance = drawn.Instance,
                      .SlotMaterials = drawn.SlotMaterials,
                      .ToWorld = toWorld,
                      .MovedByPhysics = IsMovedByPhysics(world, entity),
                      .AffectsBakedLighting = renderer.AffectsBakedLighting };
}

void SceneRenderQueueBuilder::BuildMeshQueue(const EditorDocument& document, OutlineFrame* outlines)
{
    PlacedMeshes.Reset();
    ShownMeshes.clear();

    const EditorScene& scene = document.GetScene();
    const World& world = scene.GetRegistry().Components;
    const auto emit = [&](EntityId entity, const ResolvedMesh& drawn) {
        EmitMeshSections(drawn.Instance, *drawn.Mesh, drawn.SlotMaterials, Materials, PlacedMeshes);
        if (RenderQueue* mask = outlines != nullptr ? outlines->QueueFor(entity) : nullptr)
            EmitMeshSections(drawn.Instance, *drawn.Mesh, drawn.SlotMaterials, Materials, *mask);
    };
    for (const EntityId entity : scene.GetAllEntities())
    {
        const Transform3f* toWorld = scene.TryGetWorldTransform(entity);
        if (toWorld == nullptr || !scene.IsEntityEffectivelyVisible(entity))
            continue;
        if (const StaticMeshComponent* renderer = world.TryGet<StaticMeshComponent>(entity))
            if (const std::optional<ResolvedMesh> drawn = Resolve(*renderer, *toWorld))
            {
                emit(entity, *drawn);
                ShownMeshes.push_back(ShownAs(world, entity, *renderer, *toWorld, *drawn));
            }
        if (const SkinnedMeshComponent* renderer = world.TryGet<SkinnedMeshComponent>(entity))
            if (const std::optional<ResolvedMesh> drawn = Resolve(*renderer, *toWorld))
                emit(entity, *drawn);
    }
}

namespace
{
    // A cooked mesh's triangles as line pairs, each shared edge once.
    std::vector<Vec3d> TriangleEdgeLines(const MeshGeometry& geometry)
    {
        std::vector<Vec3d> lines;
        std::unordered_set<std::uint64_t> seen;
        for (std::size_t i = 0; i + 2 < geometry.Indices.size(); i += 3)
            for (std::size_t k = 0; k < 3; ++k)
            {
                const std::uint32_t a = geometry.Indices[i + k];
                const std::uint32_t b = geometry.Indices[i + (k + 1) % 3];
                if (a >= geometry.Vertices.size() || b >= geometry.Vertices.size())
                    continue;
                const std::uint64_t key = (std::uint64_t{ std::min(a, b) } << 32) | std::max(a, b);
                if (!seen.insert(key).second)
                    continue;
                lines.push_back(geometry.Vertices[a].Position);
                lines.push_back(geometry.Vertices[b].Position);
            }
        return lines;
    }
}

void SceneRenderQueueBuilder::ClearLightmapPreview()
{
    // The preview overwrote the brush queue; the live draws go back in.
    if (PreviewRegistry != nullptr)
        EmittedVersion.reset();
    PreviewRegistry.reset();
    PreviewEdges.clear();
    PreviewStale = false;
}

void SceneRenderQueueBuilder::SetLightmapPreview(const LightmapPreviewSource& source)
{
    ClearLightmapPreview();

    // The cook writes a binary .smap; read it as the game does, then into an
    // editor registry through the scene serializers.
    std::vector<std::byte> bytes;
    SmapContents contents;
    SmapError readError{ "the file cannot be read" };
    if (!ReadFileBytes(source.CookedScenePath, bytes)
        || !ReadSmap(bytes, EditorSceneSerializers(), contents, &readError))
    {
        Log.Error("compiled view: cannot read '{}': {}",
                  source.CookedScenePath.generic_string(), readError.Message);
        return;
    }

    auto registry = std::make_unique<Registry>();
    InitializeSceneRegistry(*registry, Assets.Stores());
    // The engine vocabulary comes with the registry; a loaded module's does
    // not, and a scene naming one of its tags would refuse to load without it.
    InstallEditorModuleVocabulary(registry->Components);
    SceneSerializationContext context(Logging, &Assets);
    SceneLoadError loadError;
    if (!LoadSceneSmap(contents, *registry, EditorSceneSerializers(), context, &loadError))
    {
        Log.Error("compiled view: scene load error in '{}': {}",
                  source.CookedScenePath.generic_string(), loadError.Message);
        return;
    }

    // The cooked scene carries local transforms plus parentage; compose the
    // world transforms once. The snapshot never mutates, so one propagation is
    // exact for its lifetime -- the runtime does the same thing every frame.
    PropagateTransforms(registry->Components);

    // The cooked triangles, for the wireframe: each distinct mesh read once,
    // then placed wherever the scene draws it.
    const World& world = registry->Components;
    if (world.IsRegistered<StaticMeshComponent>() && world.IsRegistered<WorldTransform>())
    {
        const std::shared_ptr<const AssetCatalog> catalog = Assets.CatalogSnapshot();
        std::unordered_map<std::uint64_t, std::size_t> edgesOf;
        world.ForEachComponent<StaticMeshComponent>(
            [&](EntityId entity, const StaticMeshComponent& renderer)
            {
                const WorldTransform* transform = world.TryGet<WorldTransform>(entity);
                if (!renderer.Visible || transform == nullptr)
                    return;
                const std::uint64_t token = renderer.Mesh.ToToken();
                const auto [at, added] = edgesOf.try_emplace(token, PreviewEdges.size());
                if (added)
                {
                    PreviewEdges.emplace_back();
                    const std::string_view path = Assets.GetPathForLease(AssetType::StaticMesh, token);
                    if (path.empty())
                        return;
                    MeshGeometry geometry;
                    std::string error;
                    if (ReadRecordedMesh(catalog->FindByPath(path), geometry, error))
                        PreviewEdges.back().Lines = TriangleEdgeLines(geometry);
                    else
                        Log.Error("compiled view: could not read mesh '{}': {}", path, error);
                }
                PreviewEdges[at->second].Rows.push_back(transform->Value.ToMat4());
            });
        std::erase_if(PreviewEdges, [](const CompiledEdges& edges) { return edges.Lines.empty(); });
    }

    PreviewRegistry = std::move(registry);
    PreviewDocHash = CurrentDocHash;
    PreviewUnverified = !source.CookedThisSession;
    PreviewStale = PreviewUnverified;
    Log.Info("compiled view: loaded '{}'", source.CookedScenePath.generic_string());
}

void SceneRenderQueueBuilder::EmitPreviewQueue()
{
    Brushes.Reset();
    StillBrushesAreCurrent = false;
    ShownMeshes.clear();
    const World& world = PreviewRegistry->Components;

    // Per partition, through the same resolution the runtime uses. Collapsing
    // every zone's atlas to one pair of indices stamped whichever zone happened
    // to be visited last onto every other zone's meshes, so a multi-zone
    // preview disagreed with the game it is previewing.
    //
    // The filter set is built first because the runtime's collector takes the
    // frame's resident partitions, and a preview snapshot wants all of them.
    std::vector<ZoneLightmapIndices> lightmapTable;
    if (PreviewLightmaps && Textures != nullptr && world.IsRegistered<ZoneLightmapComponent>())
    {
        StoragePartitionSet lightmapPartitions;
        world.ForEachComponent<ZoneLightmapComponent>(
            [&](EntityId entity, const ZoneLightmapComponent&)
            {
                lightmapPartitions.Add(world.GetEntityPartition(entity));
            });

        std::vector<ZoneLightmapBinding> bindings;
        std::vector<std::pair<StoragePartitionId, ZoneLightmapIndices>> resolved;
        CollectZoneLightmaps(world, lightmapPartitions, bindings);
        ResolveZoneLightmapIndices(bindings, *Textures, resolved);
        BuildZoneLightmapTable(resolved, lightmapTable);
    }

    if (!world.IsRegistered<WorldTransform>())
        return Brushes.Sort();
    if (world.IsRegistered<StaticMeshComponent>())
        world.ForEachComponent<StaticMeshComponent>([&](EntityId entity, const StaticMeshComponent& renderer) {
            const WorldTransform* transform = world.TryGet<WorldTransform>(entity);
            std::optional<ResolvedMesh> drawn =
                transform != nullptr ? Resolve(renderer, transform->Value) : std::nullopt;
            if (!drawn.has_value())
                return;
            const ZoneLightmapIndices lightmap = LookupZoneLightmap(lightmapTable, world.GetEntityPartition(entity));
            drawn->Instance.LightmapTextureIndex = lightmap.Lightmap;
            drawn->Instance.AoTextureIndex = lightmap.Ao;
            drawn->Instance.LightmapScaleBias = renderer.LightmapScaleBias;
            EmitMeshSections(drawn->Instance, *drawn->Mesh, drawn->SlotMaterials, Materials, Brushes);
            ShownMeshes.push_back(ShownAs(world, entity, renderer, transform->Value, *drawn));
        });

    // Skinned placements appear in the preview too: the cooked scene carries
    // them (the runtime draws them), and a character vanishing when the
    // preview toggles would misrepresent the cook. No lightmap stamp.
    if (world.IsRegistered<SkinnedMeshComponent>())
        world.ForEachComponent<SkinnedMeshComponent>([&](EntityId entity, const SkinnedMeshComponent& renderer) {
            const WorldTransform* transform = world.TryGet<WorldTransform>(entity);
            if (transform == nullptr)
                return;
            if (const std::optional<ResolvedMesh> drawn = Resolve(renderer, transform->Value))
                EmitMeshSections(drawn->Instance, *drawn->Mesh, drawn->SlotMaterials, Materials, Brushes);
        });
    Brushes.Sort();
}

void SceneRenderQueueBuilder::BuildLights(const EditorDocument& document)
{
    // Reset() clears only the packed counts; the ambient tints and shadow
    // tunables are owned by the caller (EditorRenderFeature stamps them from
    // render.* cvars before Build), so we leave them untouched here. The
    // shadow-view gather below reads ShadowSoftness, which is why the stamp
    // has to happen first.
    SceneLights.Reset();
    LightSelectionCurrent = false;
    EditorLightGather gathered = GatherEditorLights(
        document, SceneLights.ShadowSoftness);
    LightCandidates = std::move(gathered.Candidates);
    LightsHash = gathered.ContentHash;
}

std::span<const SpotShadowRequest> SceneRenderQueueBuilder::BuildShadowRequests(
    const Vec<3>& viewOrigin)
{
    SelectForwardLights(LightCandidates, viewOrigin, SceneLights,
                        ShadowRequests, PointShadowRequests);
    LightSelectionCurrent = true;
    return ShadowRequests;
}

std::span<const PointShadowRequest> SceneRenderQueueBuilder::BuildPointShadowRequests(
    const Vec<3>& viewOrigin)
{
    if (!LightSelectionCurrent)
    {
        SelectForwardLights(LightCandidates, viewOrigin, SceneLights,
                            ShadowRequests, PointShadowRequests);
        LightSelectionCurrent = true;
    }
    return PointShadowRequests;
}

void SceneRenderQueueBuilder::BuildShadowCasters(const EditorDocument& document)
{
    SceneCasters.Reset();

    const EditorScene& scene = document.GetScene();
    const Registry& registry = scene.GetRegistry();

    // The brush casters are retained (RebuildBrushCasters) and bulk-copied
    // here: plain items and records, no geometry recomputed per frame.
    SceneCasters.Items.insert(SceneCasters.Items.end(), BrushCasters.Items.begin(),
                              BrushCasters.Items.end());
    SceneCasters.Records.insert(SceneCasters.Records.end(), BrushCasters.Records.begin(),
                                BrushCasters.Records.end());

    const World& world = registry.Components;
    for (const EntityId entity : scene.GetAllEntities())
    {
        if (!scene.IsEntityEffectivelyVisible(entity))
            continue;
        const StaticMeshComponent* renderer = world.TryGet<StaticMeshComponent>(entity);
        if (renderer == nullptr)
            continue;
        const GpuStaticMesh* mesh = Meshes.Get(renderer->Mesh);
        const std::vector<MaterialHandle>* sectionMaterials =
            MaterialSets.Get(renderer->Materials);
        const Transform3f* transform = scene.TryGetWorldTransform(entity);
        if (mesh == nullptr || sectionMaterials == nullptr || transform == nullptr)
            continue;

        const ShadowCasterGatherResult gathered = AppendShadowCasters(
            *renderer, *mesh, *sectionMaterials, Materials,
            transform->ToMat4(), SceneCasters);
        if (gathered.EffectiveSectionMask == 0)
            continue;

        AppendShadowCasterRecord(SceneCasters, MakeRenderEntityKey(registry, entity),
                                 renderer->Mesh, renderer->Materials, gathered);
    }
}
