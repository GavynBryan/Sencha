#include "DocumentCookInputData.h"

#include "BakeTriangleGather.h"
#include "CookSourceFiles.h"
#include "NavigationCookInput.h"
#include "EditorDocument.h"

#include <core/assets/AssetPath.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/hash/ContentHash.h>
#include <core/logging/LoggingProvider.h>
#include <navigation/NavLinkComponent.h>
#include <physics/components/FluidVolume.h>
#include <render/IrradianceVolumeComponent.h>
#include <render/LightGpuTypes.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <render/StaticMeshComponent.h>
#include <world/registry/Registry.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/scene/SceneInstance.h>
#include <world/serialization/SceneSerializer.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "DocumentSerialization.h"
#include "document/BrushComponents.h"
#include "document/EntityLabel.h"
#include "document/FluidSurfaceCook.h"
#include "document/FluidSurfaceGrid.h"
#include "document/VolumeSensorCook.h"

#include <core/serialization/JsonArchive.h>
#include <format>

// Lights resolved to world-space bake inputs. Direct lights feed the lightmap
// (their diffuse bakes there and they leave the runtime forward set, so a
// bake is the only thing that makes them visible); with includeIndirect the
// set widens to Indirect lights, whose direct stays dynamic but whose bounce
// feeds the probe bake. Spot cone parameters reuse the runtime packing so the
// baked cone matches the shader cone exactly.
std::vector<BakeDirectLight> CollectBakeLights(const World& world, bool includeIndirect)
{
    const auto contributes = [includeIndirect](LightBakeContribution bake)
    {
        return bake == LightBakeContribution::Direct
            || (includeIndirect && bake == LightBakeContribution::Indirect);
    };

    std::vector<BakeDirectLight> lights;
    if (!world.IsRegistered<LocalTransform>())
        return lights;

    if (world.IsRegistered<PointLightComponent>())
    {
        world.ForEachComponent<PointLightComponent>(
            [&](EntityId entity, const PointLightComponent& light)
            {
                if (!contributes(light.BakeContribution))
                    return;
                const LocalTransform* transform = world.TryGet<LocalTransform>(entity);
                if (transform == nullptr)
                    return;
                BakeDirectLight baked{};
                baked.Kind = BakeLightKind::Point;
                baked.Position = transform->Value.Position;
                baked.Color = light.Color;
                baked.Intensity = light.Intensity;
                baked.Range = light.Range;
                lights.push_back(baked);
            });
    }

    if (world.IsRegistered<SpotLightComponent>())
    {
        world.ForEachComponent<SpotLightComponent>(
            [&](EntityId entity, const SpotLightComponent& light)
            {
                if (!contributes(light.BakeContribution))
                    return;
                const LocalTransform* transform = world.TryGet<LocalTransform>(entity);
                if (transform == nullptr)
                    return;
                const Vec<3> direction = transform->Value.Forward();
                const GpuLight packed =
                    MakeSpotGpuLight(transform->Value.Position, direction, light);
                BakeDirectLight baked{};
                baked.Kind = BakeLightKind::Spot;
                baked.Position = transform->Value.Position;
                baked.Color = light.Color;
                baked.Intensity = light.Intensity;
                baked.Range = light.Range;
                baked.Direction = Vec3d(packed.DirectionCone.X,
                                        packed.DirectionCone.Y,
                                        packed.DirectionCone.Z);
                baked.ConeScale = packed.ConeScale;
                baked.ConeOffset = packed.ConeOffset;
                lights.push_back(baked);
            });
    }

    return lights;
}

namespace
{
std::vector<ProbeVolumeInput> CollectProbeVolumes(const World& world)
{
    std::vector<ProbeVolumeInput> volumes;
    if (!world.IsRegistered<LocalTransform>()
        || !world.IsRegistered<IrradianceVolumeComponent>())
        return volumes;

    world.ForEachComponent<IrradianceVolumeComponent>(
        [&](EntityId entity, const IrradianceVolumeComponent& volume)
        {
            const LocalTransform* transform = world.TryGet<LocalTransform>(entity);
            if (transform == nullptr || volume.CellSize <= 0.0f)
                return;
            ProbeVolumeInput input;
            input.Grid = GridTransform3d::FromBounds(
                Aabb3d::FromCenterHalfExtent(transform->Value.Position,
                                             volume.HalfExtents),
                volume.CellSize);
            input.Priority = volume.Priority;
            volumes.push_back(input);
        });
    return volumes;
}

// A mesh an entity places, as the cook reads it.
struct PlacedMesh
{
    EntityId Entity;
    StaticMeshComponent Renderer;
    Transform3f ToWorld = Transform3f::Identity();
    std::shared_ptr<const MeshGeometry> Geometry;
    std::vector<AssetRef> SlotMaterials;
};

// In entity order. The geometry is read from disk, since the runtime caches hold none on the CPU.
// None when `assets` is null, for nothing then says which file a handle names.
std::vector<PlacedMesh> CollectPlacedMeshes(const EditorDocument& document, const RuntimeAssets* assets,
                                            CookSourceFiles& files)
{
    const World& world = document.GetRegistry().Components;
    std::vector<PlacedMesh> placed;
    if (assets == nullptr || !world.IsRegistered<StaticMeshComponent>())
        return placed;
    world.ForEachComponent<StaticMeshComponent>([&](EntityId entity, const StaticMeshComponent& renderer) {
        const Transform3f* toWorld = document.GetScene().TryGetWorldTransform(entity);
        const std::string_view path = assets->Assets.GetPathForLease(AssetType::StaticMesh, renderer.Mesh.ToToken());
        if (toWorld == nullptr || path.size() <= kAssetPathPrefix.size())
            return;
        PlacedMesh mesh{ entity, renderer, *toWorld, files.FindMesh(path), {} };
        if (mesh.Geometry == nullptr)
            return;
        if (const std::vector<MaterialHandle>* slots = assets->MaterialSets.Get(renderer.Materials))
            for (const MaterialHandle slot : *slots)
                mesh.SlotMaterials.push_back(AssetRef{
                    AssetType::Material,
                    std::string(assets->Assets.GetPathForLease(AssetType::Material, slot.ToToken())) });
        placed.push_back(std::move(mesh));
    });
    return placed;
}

// The metres one sheet width and one sheet height cover where the triangles stretch most, measured
// on the placed triangles so scale is included. Zero on an axis the sheet does not use.
Vec2d SheetExtentInWorld(const MeshGeometry& geometry, const Mat4& toWorld)
{
    Vec2d extent{ 0.0f, 0.0f };
    const auto corner = [&](std::size_t index) -> const StaticMeshVertex& {
        return geometry.Vertices[geometry.Indices[index]];
    };
    for (std::size_t i = 0; i + 2 < geometry.Indices.size(); i += 3)
        for (std::size_t edge = 0; edge < 3; ++edge)
        {
            const StaticMeshVertex& a = corner(i + edge);
            const StaticMeshVertex& b = corner(i + (edge + 1) % 3);
            const float metres = (toWorld.TransformPoint(b.Position) - toWorld.TransformPoint(a.Position)).Magnitude();
            const float across = std::abs(b.LightmapU - a.LightmapU) / 65535.0f;
            const float down = std::abs(b.LightmapV - a.LightmapV) / 65535.0f;
            if (across > 1e-5f)
                extent.X = std::max(extent.X, metres / across);
            if (down > 1e-5f)
                extent.Y = std::max(extent.Y, metres / down);
        }
    return extent;
}

// The placed meshes a light bake can write to: those unwrapped for a lightmap.
std::vector<LightmapPlacement> LightmapPlacementsOf(std::span<const PlacedMesh> meshes, CookSourceFiles& files)
{
    const auto isDecal = [&files](const AssetRef& material) { return files.IsDecal(material); };
    std::vector<LightmapPlacement> placements;
    for (const PlacedMesh& mesh : meshes)
    {
        if (!GeometryHasLightmapUvs(*mesh.Geometry))
            continue;
        const Mat4 toWorld = mesh.ToWorld.ToMat4();
        const Vec2d extent = SheetExtentInWorld(*mesh.Geometry, toWorld);
        if (extent.X <= 0.0f && extent.Y <= 0.0f)
            continue;
        LightmapPlacement& placement = placements.emplace_back();
        placement.Entity = mesh.Entity;
        placement.ToWorld = toWorld;
        placement.Geometry = mesh.Geometry;
        placement.WorldExtent = Vec2d{ std::max(extent.X, 1e-3f), std::max(extent.Y, 1e-3f) };
        placement.OccludingSections = mesh.Renderer.AffectsBakedLighting
            ? SectionsThatOcclude(*mesh.Geometry, mesh.SlotMaterials, isDecal)
            : 0;
    }
    return placements;
}

// Every surface the lightmap charts: brushes, and placements whether or not
// they cast into the bake.
Aabb3d LightmapReceiverBounds(const DocumentCookSnapshot& snapshot)
{
    Aabb3d bounds = Aabb3d::Empty();
    for (const CookBrushGeometry& brush : snapshot.Brushes.Render)
        bounds.ExpandToInclude(brush.WorldBounds);
    for (const LightmapPlacement& placement : snapshot.Placements)
        for (const StaticMeshVertex& vertex : placement.Geometry->Vertices)
            bounds.ExpandToInclude(placement.ToWorld.TransformPoint(vertex.Position));
    return bounds;
}

// A sensor volume reaches the level as its entity, carrying the collider its
// box cooks to; every other brush is geometry the cells and collision carry.
// A hidden one is left out, as a hidden brush is.
bool PassesThrough(const EditorDocument& document, EntityId entity)
{
    const World& world = document.GetRegistry().Components;
    if (document.GetScene().TryGetBrush(entity) == nullptr)
        return true;
    return world.IsRegistered<VolumeSensor>() && world.HasComponent<VolumeSensor>(entity)
        && document.GetScene().IsEntityEffectivelyVisible(entity);
}

JsonValue BuildPassthroughScene(const EditorDocument& document,
                                LoggingProvider& logging,
                                AssetSystem* assets,
                                std::unordered_map<EntityIndex, std::uint32_t>& sceneIndices,
                                std::vector<std::string>& refused)
{
    SceneSerializationContext context(logging, assets);
    JsonValue serialized =
        SaveSceneJson(document.GetRegistry(), EditorSceneSerializers(), context);
    const JsonValue* sourceEntities = serialized.Find("entities");
    const JsonValue* sourceHierarchy = serialized.Find("hierarchy");
    if (sourceEntities == nullptr || !sourceEntities->IsArray()
        || sourceHierarchy == nullptr || !sourceHierarchy->IsArray())
        return {};

    const std::vector<EntityId> alive =
        document.GetRegistry().Components.GetAliveEntities();
    if (alive.size() != sourceEntities->AsArray().size())
        return {};

    std::vector<std::uint32_t> remap(alive.size(), UINT32_MAX);
    JsonValue::Array entities;
    for (std::size_t oldIndex = 0; oldIndex < alive.size(); ++oldIndex)
    {
        const EntityId entity = alive[oldIndex];
        if (!PassesThrough(document, entity))
            continue;
        std::optional<Collider> sensor;
        if (document.GetScene().TryGetBrush(entity) != nullptr)
        {
            std::string reason;
            sensor = CookVolumeSensor(document.GetScene(), entity, reason);
            if (!sensor)
            {
                refused.push_back(std::format("sensor volume '{}' cannot cook: {}", EntityLabel(document, entity),
                                              reason));
                continue;
            }
        }

        remap[oldIndex] = static_cast<std::uint32_t>(entities.size());
        sceneIndices.emplace(entity.Index, remap[oldIndex]);
        JsonValue entityJson = sourceEntities->AsArray()[oldIndex];
        if (JsonValue* components = entityJson.Find("components");
            components != nullptr && components->IsObject())
        {
            // Editor-only components are absent from the runtime schema, and
            // an unknown component key fails the zone import by design.
            std::erase_if(components->AsObject(),
                [](const auto& field) { return IsEditorOnlyComponent(field.first); });

            // Navigation links are cooked into the zone's navigation file;
            // the runtime reads them from there, never from the scene.
            std::erase_if(components->AsObject(),
                [](const auto& field) { return field.first == TypeSchema<NavLink>::Name; });

            if (sensor)
            {
                JsonWriteArchive collider;
                SceneComponentSerialization::SaveFields(collider, *sensor, context,
                                                        &document.GetRegistry().Components);
                components->AsObject().push_back({ std::string(TypeSchema<Collider>::Name), collider.TakeValue() });
            }

            // Expanded placement members carry their instance identity into
            // the cooked scene (locked decision D1): the placement id, and
            // the source as its asset path -- the cook stamps it to a stable
            // id exactly like every other ref.
            if (const SceneInstanceId owner = document.SceneInstanceOwnerOf(entity);
                owner.IsValid())
            {
                components->AsObject().push_back({ "scene_instance",
                    JsonValue(JsonValue::Object{
                        { "source", JsonValue(document.SceneInstanceSourceOf(entity)) },
                        { "id", JsonValue(SceneInstanceIdToString(owner)) },
                    }) });
            }
        }
        entities.push_back(std::move(entityJson));
    }

    JsonValue::Array hierarchy;
    for (const JsonValue& relation : sourceHierarchy->AsArray())
    {
        const JsonValue* child = relation.Find("child");
        const JsonValue* parent = relation.Find("parent");
        if (child == nullptr || !child->IsNumber()
            || parent == nullptr || !parent->IsNumber())
            continue;
        const std::uint32_t oldChild = static_cast<std::uint32_t>(child->AsNumber());
        const std::uint32_t oldParent = static_cast<std::uint32_t>(parent->AsNumber());
        if (oldChild >= remap.size() || oldParent >= remap.size()
            || remap[oldChild] == UINT32_MAX || remap[oldParent] == UINT32_MAX)
            continue;
        hierarchy.push_back(JsonValue(JsonValue::Object{
            { "child", JsonValue(static_cast<double>(remap[oldChild])) },
            { "parent", JsonValue(static_cast<double>(remap[oldParent])) },
        }));
    }

    return JsonValue(JsonValue::Object{
        { "version", JsonValue(1.0) },
        { "entities", JsonValue(std::move(entities)) },
        { "hierarchy", JsonValue(std::move(hierarchy)) },
    });
}

CookDiagnostic FluidCellDiagnostic(const std::string& volume, float asked, float cut)
{
    return { .Severity = CookDiagnosticSeverity::Warning,
             .Rule = "fluid.surface.cell",
             .Message = std::format("fluid volume '{}' asks for a surface_cell of {:.2f} m and is cut into cells of "
                                    "{:.2f} m: one is from {:.2f} to {:.2f} m across, and a surface has at most {}",
                                    volume, asked, cut, kMinFluidSurfaceCell, kMaxFluidSurfaceCell,
                                    kMaxFluidSurfaceCells) };
}

// A fluid volume that is visible in game draws its surface. One without a brush
// has nothing to draw; a hidden one is not in the scene. A brush that is no sensor
// would hold no fluid, so it is refused.
std::vector<FluidSurfaceCookInput> CollectFluidSurfaces(
    const EditorDocument& document, const std::unordered_map<EntityIndex, std::uint32_t>& sceneIndices,
    std::vector<CookDiagnostic>& diagnostics, std::vector<std::string>& refused)
{
    const EditorScene& scene = document.GetScene();
    const World& world = document.GetRegistry().Components;
    std::vector<FluidSurfaceCookInput> surfaces;
    for (const EntityId entity : world.GetAliveEntities())
    {
        if (!IsFluidBrush(scene, entity))
            continue;
        const auto index = sceneIndices.find(entity.Index);
        if (index == sceneIndices.end())
        {
            refused.push_back(std::format("fluid volume '{}' holds no fluid without volume_sensor",
                                          EntityLabel(document, entity)));
            continue;
        }
        if (!CookSettingsOf(world, entity).VisibleInGame)
            continue;
        FluidSurface surface =
            FluidSurfaceOf(scene, entity, BrushEvaluationPolicy::Cook(), document.GetDefaultMaterial());
        if (surface.Faces.empty())
        {
            refused.push_back(std::format("fluid volume '{}' cannot draw its surface: {}",
                                          EntityLabel(document, entity), surface.Refusal));
            continue;
        }
        if (const float asked = world.TryGet<FluidVolume>(entity)->SurfaceCell; surface.Cell != asked)
            diagnostics.push_back(FluidCellDiagnostic(EntityLabel(document, entity), asked, surface.Cell));
        surfaces.push_back({ index->second, std::move(surface) });
    }
    return surfaces;
}
} // namespace

CookedTop CookedTopEntities(const EditorDocument& document)
{
    const EditorScene& scene = document.GetScene();
    const World& world = document.GetRegistry().Components;
    CookedTop top;
    for (const EntityId entity : world.GetAliveEntities())
    {
        const EntityId parent = scene.GetParent(entity);
        if (PassesThrough(document, entity) && (!parent.IsValid() || !PassesThrough(document, parent)))
            top.Entities.push_back(entity);
        // A sensor volume passes through as an entity and cooks its faces as well.
        // Only the Render stream makes cells, so a brush not visible in game has none.
        if (scene.TryGetBrush(entity) != nullptr && scene.IsEntityEffectivelyVisible(entity)
            && scene.RoleOf(entity) == BrushRole::Solid && CookSettingsOf(world, entity).VisibleInGame)
            top.Cells.push_back(entity);
    }
    return top;
}

DocumentCookInput::DocumentCookInput(std::unique_ptr<Data> data)
    : Input(std::move(data))
{
}

DocumentCookInput::DocumentCookInput(DocumentCookInput&&) noexcept = default;
DocumentCookInput& DocumentCookInput::operator=(DocumentCookInput&&) noexcept = default;
DocumentCookInput::~DocumentCookInput() = default;

const DocumentCookRequest& DocumentCookInput::Request() const { return Input->Request; }
const DocumentCookSnapshot& DocumentCookInput::Snapshot() const { return Input->Snapshot; }

namespace
{
    SurfaceByMaterialPath SurfacesOf(std::span<const CookBrushGeometry> brushes, CookSourceFiles& files)
    {
        SurfaceByMaterialPath surfaces;
        for (const CookBrushGeometry& brush : brushes)
            for (const CookFace& face : brush.Faces)
                if (const auto [at, added] = surfaces.try_emplace(face.Material.Path); added)
                    if (const MaterialDescription* material = files.FindMaterial(face.Material))
                        at->second = material->Surface;
        std::erase_if(surfaces, [](const auto& entry) { return entry.second.empty(); });
        return surfaces;
    }

    std::set<std::string, std::less<>> BrushFaceDecalMaterialPathsOf(std::span<const CookBrushGeometry> brushes,
                                                                     CookSourceFiles& files)
    {
        std::set<std::string, std::less<>> decals;
        for (const CookBrushGeometry& brush : brushes)
            for (const CookFace& face : brush.Faces)
                if (files.IsDecal(face.Material))
                    decals.insert(face.Material.Path);
        return decals;
    }

    // Whether a material is fully opaque. One that cannot be read is not: it hides
    // nothing, so the worst a missing material does is leave faces in.
    std::function<FaceSight(const AssetRef&)> MaterialSight(CookSourceFiles& files)
    {
        return [&files](const AssetRef& material) {
            const MaterialDescription* description = files.FindMaterial(material);
            if (description == nullptr)
                return FaceSight{};
            return FaceSight{ description->AlphaMode == MaterialAlphaMode::Opaque, description->DoubleSided };
        };
    }

    bool WearsDecal(const BrushEvaluated& brush, const AssetRef& levelDefault, CookSourceFiles& files)
    {
        return std::ranges::any_of(brush.Pieces, [&](const BrushPiece& piece) {
            return std::ranges::any_of(piece.Mesh->Faces, [&](const BrushFace& face) {
                return files.IsDecal(EffectiveMaterial(face.Material, levelDefault));
            });
        });
    }

    void WarnOfBrushesWearingDecals(const EditorDocument& document, CookSourceFiles& files,
                                    std::vector<CookDiagnostic>& diagnostics)
    {
        for (const EntityId entity : CookedTopEntities(document).Cells)
        {
            const BrushEvaluated* brush = document.GetScene().TryGetBrushPieces(entity, BrushEvaluationPolicy::Cook());
            if (brush == nullptr || !WearsDecal(*brush, document.GetDefaultMaterial(), files))
                continue;
            CookDiagnostic& diagnostic = diagnostics.emplace_back();
            diagnostic.Severity = CookDiagnosticSeverity::Warning;
            diagnostic.Source = CookDiagnosticSource::Document;
            diagnostic.Rule = "brush.material.decal";
            diagnostic.Message = EntityLabel(document, entity)
                + " has a face painted with a decal material. A decal lies over a surface and this one has none"
                  " behind it, so what is past the brush shows through";
        }
    }

    template <typename IsWantedFn>
    std::vector<Triangle3d> TrianglesOfFaces(std::span<const CookBrushGeometry> brushes, const IsWantedFn& isWanted)
    {
        std::vector<Triangle3d> triangles;
        for (const CookBrushGeometry& brush : brushes)
            for (const CookFace& face : brush.Faces | std::views::filter(isWanted))
                for (std::size_t i = 0; i + 2 < face.Triangles.size(); i += 3)
                    triangles.push_back(Triangle3d{ face.Triangles[i].Position, face.Triangles[i + 1].Position,
                                                    face.Triangles[i + 2].Position });
        return triangles;
    }

    // The neighbours as light reads them. What the acoustics read of them is collected on its own.
    std::vector<ProbeHaloZone> WithoutSolids(std::span<const ProbeHaloZone> zones)
    {
        std::vector<ProbeHaloZone> halo;
        for (const ProbeHaloZone& zone : zones)
            halo.push_back({ .ContentHash = zone.ContentHash,
                             .Bounds = zone.Bounds,
                             .Triangles = zone.Triangles,
                             .Solids = {} });
        return halo;
    }

    void CollectSolids(std::span<const ProbeHaloZone> neighbours, bool forAcoustics, DocumentCookSnapshot& snapshot)
    {
        snapshot.Solid = CollectStaticCollisionGeometry(snapshot.Brushes.CollisionBrushes(), snapshot.Surfaces);
        if (forAcoustics)
            snapshot.Acoustics = CollectAcousticCookInput(snapshot.Solid, neighbours);
    }

    CookDiagnostic BrushNoteDiagnostic(const EditorDocument& document, const CookBrushNote& note)
    {
        CookDiagnostic diagnostic;
        diagnostic.Severity = CookDiagnosticSeverity::Warning;
        diagnostic.Source = CookDiagnosticSource::Document;
        const std::string brush = EntityLabel(document, note.Entity);
        switch (note.What)
        {
        case CookBrushNote::Kind::DrawnTwice:
            diagnostic.Rule = "brush.cleanup.drawn_twice";
            diagnostic.Message = brush + " and " + EntityLabel(document, note.Other)
                + " draw faces in the same place with different materials; the cook keeps one of them";
            break;
        case CookBrushNote::Kind::Buried:
            diagnostic.Rule = "brush.cleanup.buried_surface";
            diagnostic.Message = brush
                + " lies wholly inside solid brushes, so none of it would be seen; it cooks with all its faces."
                  " Cut the solids with a Subtract brush to make space for it";
            break;
        case CookBrushNote::Kind::Uncleaned:
            diagnostic.Rule = "brush.cleanup.uncleaned";
            diagnostic.Message = brush + " could not be checked for hidden faces; it cooks with all of them";
            break;
        case CookBrushNote::Kind::UnknownGroup:
            diagnostic.Rule = "brush.cleanup.unknown_group";
            diagnostic.Message = brush + " names a cleanup group this level does not have; it cleans as Main";
            break;
        case CookBrushNote::Kind::ShapeAsDrawn:
            diagnostic.Rule = "brush.collision.not_solid";
            diagnostic.Message = brush
                + " collides as a Box or Hull, which needs a closed brush facing outward; it collides as drawn";
            break;
        case CookBrushNote::Kind::Unseen:
            diagnostic.Rule = "brush.cook.does_nothing";
            diagnostic.Message = brush + " is not visible in game and does not collide, so it cooks to nothing";
            break;
        }
        return diagnostic;
    }
}

std::optional<DocumentCookInput> CollectDocumentCookInput(
    const EditorDocument& document,
    CookSourceFiles& files,
    double cellSize,
    LoggingProvider& logging,
    RuntimeAssets* assets,
    const LightingCookParams& lightmapParams,
    const WorldCookZoneInput& fromWorld,
    const DocumentCookOptions& options,
    std::string* error)
{
    // The cook consumes the live registry, and the projection is part of it.
    // Anything unresolved -- a source that failed, a path with no recorded id,
    // an override aimed at nothing -- would cook a scene that silently differs
    // from what the placement means, so it refuses instead.
    if (document.IsAbstract())
    {
        if (error != nullptr)
            *error = "'" + document.SourceAssetPath()
                + "' is abstract: it is extended or included, never cooked";
        return std::nullopt;
    }
    if (const auto& projection = document.GetProjectionDiagnostics();
        !projection.Clean())
    {
        std::string message = "scene instances did not fully resolve:";
        if (!projection.ResolveError.empty())
            message += " " + projection.ResolveError;
        for (const std::string& missing : projection.MissingIds)
            message += " [missing id] " + missing;
        for (const std::string& dangling : projection.DanglingOverrides)
            message += " [dangling override] " + dangling;
        for (const std::string& composition : projection.Composition)
            message += " [composition] " + composition;
        if (error != nullptr)
            *error = message;
        return std::nullopt;
    }

    const auto fail = [error](std::string message) -> std::optional<DocumentCookInput>
    {
        if (error != nullptr)
            *error = std::move(message);
        return std::nullopt;
    };

    auto data = std::make_unique<DocumentCookInput::Data>();
    DocumentCookRequest& request = data->Request;
    DocumentCookSnapshot& snapshot = data->Snapshot;

    request.Profile = options.Profile != nullptr
        ? *options.Profile
        : BuiltInCookProfiles().front();
    request.Graph = ResolveDocumentCookGraph(request.Profile);
    if (!request.Graph.Valid)
        return fail("invalid cook profile: " + request.Graph.Error);
    request.ForceRebuild = options.ForceRebuild;
    request.OutputNamespace = options.OutputNamespace;
    request.Control = options.Control;
    request.CellSize = cellSize;

    // Local selection flags drive lazy collection: gather only what the resolved
    // graph runs and the profile publishes. Selection itself lives in the graph
    // (request.Selects), never in a stored Run* boolean.
    const auto selected = [&request](std::string_view step, std::string_view family)
    {
        return request.Selects(step)
            && request.Disposition(family) != CookOutputDisposition::Withdraw;
    };
    const bool selectDirect =
        selected(CookStepIds::DirectLightmap, CookOutputFamilies::DirectLightmap);
    const bool selectAo =
        selected(CookStepIds::AmbientOcclusion, CookOutputFamilies::AmbientOcclusion);
    const bool selectProbe =
        selected(CookStepIds::IrradianceProbes, CookOutputFamilies::IrradianceProbes);
    const bool selectNavigation =
        selected(CookStepIds::Navigation, CookOutputFamilies::Navigation);
    const bool selectAcoustics = selected(CookStepIds::Acoustics, CookOutputFamilies::Acoustics);

    snapshot.Lighting = lightmapParams;
    snapshot.Lighting.Ao.Enabled = lightmapParams.Ao.Enabled && selectAo;
    snapshot.Halo = WithoutSolids(fromWorld.Zones);
    snapshot.LinkedHalos.assign(fromWorld.Links.begin(), fromWorld.Links.end());

    AssetSystem* assetSystem = assets != nullptr ? &assets->Assets : nullptr;
    std::unordered_map<EntityIndex, std::uint32_t> sceneIndices;
    std::vector<std::string> refused;
    snapshot.ComposedFrom = document.ComposedFrom();
    snapshot.PassthroughScene = BuildPassthroughScene(
        document, logging, assetSystem, sceneIndices, refused);
    snapshot.FluidSurfaces = CollectFluidSurfaces(document, sceneIndices, snapshot.BrushDiagnostics, refused);
    snapshot.Presentation = document.GetPresentation();
    if (!refused.empty())
    {
        std::string message;
        for (const std::string& reason : refused)
            message += (message.empty() ? "" : "; ") + reason;
        return fail(message);
    }
    if (!snapshot.PassthroughScene.IsObject())
        return fail("could not serialize passthrough scene");

    snapshot.BakeLights = (selectDirect || selectAo)
        ? CollectBakeLights(document.GetRegistry().Components, false)
        : std::vector<BakeDirectLight>{};
    snapshot.ProbeVolumes = selectProbe
        ? CollectProbeVolumes(document.GetRegistry().Components)
        : std::vector<ProbeVolumeInput>{};
    snapshot.BounceLights = snapshot.ProbeVolumes.empty()
        ? std::vector<BakeDirectLight>{}
        : CollectBakeLights(document.GetRegistry().Components, true);
    // Light through a link bakes only into the products this cook selects, and
    // only where it can reach; the lightmap's receivers are known further down.
    Aabb3d probeBounds = Aabb3d::Empty();
    for (const ProbeVolumeInput& volume : snapshot.ProbeVolumes)
        probeBounds.ExpandToInclude(volume.Grid.Bounds());
    for (LinkedBakeHalo& linked : snapshot.LinkedHalos)
        NarrowLinkedBakeHalo(linked, selectDirect || selectAo,
                             LinkedHaloReachesProbes(linked, probeBounds,
                                                     snapshot.Lighting.Probe.MaxRayDistance));
    std::erase_if(snapshot.LinkedHalos, [](const LinkedBakeHalo& linked)
                  { return linked.DirectLights.empty() && !linked.FeedsProbes; });
    std::vector<CookBrushFailure> brushFailures;
    const CookBrushCleanupInput cleanup{ request.Profile.BrushCleanup, MaterialSight(files) };
    std::vector<CookBrushNote> cleanupNotes;
    snapshot.Brushes = CollectCookBrushes(
        document,
        BakesLightmap(snapshot) ? &snapshot.Charts : nullptr,
        snapshot.Lighting.ConeDegrees, snapshot.Lighting.LuxelSize,
        BrushEvaluationPolicy::Cook(), &brushFailures, &cleanup, &cleanupNotes);
    snapshot.Surfaces = SurfacesOf(snapshot.Brushes.CollisionBrushes(), files);
    snapshot.BrushFaceDecalMaterialPaths = BrushFaceDecalMaterialPathsOf(snapshot.Brushes.Render, files);
    WarnOfBrushesWearingDecals(document, files, snapshot.BrushDiagnostics);
    for (const CookBrushNote& note : cleanupNotes)
        snapshot.BrushDiagnostics.push_back(BrushNoteDiagnostic(document, note));
    if (!brushFailures.empty())
    {
        // A modifier stack past the hard piece limit, or a cut that cannot be
        // made, is a document error, not a brush to cook partially; name it so
        // the author can find the row.
        std::string message = "brushes cannot cook:";
        for (const CookBrushFailure& failure : brushFailures)
            message += failure.Cut.has_value()
                ? " " + EntityLabel(document, failure.Entity) + " " + std::string(BrushCutReportText(*failure.Cut)) + ";"
                : " " + EntityLabel(document, failure.Entity) + " modifier " + std::to_string(failure.Modifier)
                    + " exceeds the piece limit;";
        return fail(message.c_str());
    }
    if (selectNavigation)
    {
        NavigationSettingsLookup settings = FindNavigationSettings(files.Root());
        snapshot.Navigation = std::move(settings.Settings);
        snapshot.NavigationDiagnostics = std::move(settings.Diagnostics);
        snapshot.NavLinks = CollectNavLinks(document);
        snapshot.WorldLinkNavLinks.assign(fromWorld.NavLinks.begin(), fromWorld.NavLinks.end());
    }
    snapshot.Placements = (!BakesLightmap(snapshot) && snapshot.ProbeVolumes.empty())
        ? std::vector<LightmapPlacement>{}
        : LightmapPlacementsOf(CollectPlacedMeshes(document, assets, files), files);
    if (!snapshot.LinkedHalos.empty())
    {
        const bool lightmapBeforeReach = BakesLightmap(snapshot);
        const Aabb3d receivers = LightmapReceiverBounds(snapshot);
        for (LinkedBakeHalo& linked : snapshot.LinkedHalos)
            NarrowLinkedBakeHalo(linked, LinkedLightReaches(linked, receivers), linked.FeedsProbes);
        std::erase_if(snapshot.LinkedHalos, [](const LinkedBakeHalo& linked)
                      { return linked.DirectLights.empty() && !linked.FeedsProbes; });
        if (lightmapBeforeReach && !BakesLightmap(snapshot))
        {
            snapshot.Charts = {};
            snapshot.Brushes = CollectCookBrushes(
                document, nullptr,
                snapshot.Lighting.ConeDegrees, snapshot.Lighting.LuxelSize,
                BrushEvaluationPolicy::Cook(), nullptr, &cleanup);
            if (snapshot.ProbeVolumes.empty())
                snapshot.Placements.clear();
        }
    }
    for (LightmapPlacement& placement : snapshot.Placements)
    {
        const auto found = sceneIndices.find(placement.Entity.Index);
        if (found == sceneIndices.end())
            return fail("placed mesh is missing from passthrough scene");
        placement.SceneEntityIndex = found->second;
    }
    CollectSolids(fromWorld.Zones, selectAcoustics, snapshot);

    return DocumentCookInput(std::move(data));
}

bool LoadDocumentForCook(EditorDocument& document,
                         const std::filesystem::path& authoredScenePath,
                         const std::filesystem::path& assetsRoot,
                         RuntimeAssets* assets,
                         std::string* error)
{
    document.SetContentRoots({ assetsRoot });
    if (assets != nullptr)
        document.SetAssetEnvironment(*assets);
    return document.Load(authoredScenePath.generic_string(), error);
}

ProbeHaloZone CollectBakeHalo(const EditorDocument& document, CookSourceFiles& files, const RuntimeAssets* assets)
{
    // Pre-weld brush face triangles are geometrically the surfaces the zone's
    // own cook bakes into cell meshes (the weld dedupes vertices, it does not
    // move them), so neighbors occlude against the same geometry the zone
    // renders. Uncleaned: the faces cleanup removes are buried in solids or
    // pressed between them, where no ray from outside reaches.
    const CookBrushStreams brushes = CollectCookBrushes(document);
    const std::vector<LightmapPlacement> placements =
        LightmapPlacementsOf(CollectPlacedMeshes(document, assets, files), files);

    ProbeHaloZone zone;
    const auto occludes = [&](const CookFace& face) { return !files.IsDecal(face.Material); };
    const auto isSolid = [](const CookFace&) { return true; };
    zone.Triangles = TrianglesOfFaces(brushes.Render, occludes);
    zone.Solids = TrianglesOfFaces(brushes.CollisionBrushes(), isSolid);
    for (const LightmapPlacement& placement : placements)
        GatherWorldTriangles(*placement.Geometry, placement.OccludingSections, placement.ToWorld, zone.Triangles);

    for (const Triangle3d& triangle : zone.Triangles)
    {
        zone.Bounds.ExpandToInclude(triangle.V0);
        zone.Bounds.ExpandToInclude(triangle.V1);
        zone.Bounds.ExpandToInclude(triangle.V2);
    }
    zone.ContentHash = HashBytes64(std::as_bytes(std::span<const Triangle3d>{
        zone.Triangles.data(), zone.Triangles.size() }));
    return zone;
}

