#include "LiveDecals.h"

#include "BrushBakeCache.h"
#include "BrushDrawSet.h"
#include "document/BrushComponents.h"
#include "document/BrushCookInput.h"
#include "document/EditorDocument.h"
#include "document/SceneBrushWalk.h"
#include "document/SectionsByMaterial.h"

#include <assets/static_mesh/MeshTriangles.h>
#include <math/geometry/3d/AabbTransform.h>
#include <math/spatial/BoundsTree.h>
#include <render/MaterialCache.h>
#include <render/MeshDrawInstance.h>
#include <render/RenderQueue.h>
#include <render/TakesDecals.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <utility>

namespace
{
    std::optional<MaterialAlphaMode> AlphaModeOf(const Material* material)
    {
        return material != nullptr ? std::optional(material->AlphaMode) : std::nullopt;
    }
}

LiveDecals::LiveDecals(BrushBakeCache& bakes, const StaticMeshCache& meshes, const MaterialCache& materials)
    : Bakes(bakes)
    , Meshes(meshes)
    , Materials(materials)
{
}

LiveDecals::~LiveDecals()
{
    for (const auto& [id, drawn] : Drawn)
        DestroyLayers(drawn);
}

bool LiveDecals::Refresh(const EditorDocument& document, std::span<const DecalPlacement> decals,
                         const BrushDrawSet& brushes, std::span<const ShownMesh> placed)
{
    if (decals.empty() && Laid.empty())
        return false;
    FindSurfacesNear(decals, brushes, placed);

    std::vector<LaidDecal> before = std::exchange(Laid, {});
    auto next = before.begin();
    bool changed = false;
    for (std::size_t i = 0; i < decals.size(); ++i)
    {
        const DecalPlacement& decal = decals[i];
        const DecalFault fault = FaultInView(decal, Materials);
        const std::vector<Receiver> receivers = fault == DecalFault::None
            ? ReceiversAmong(SurfacesNear[i], decal, document, brushes, placed)
            : std::vector<Receiver>{};
        // The search skips decals that were deleted or now come later in the document; the latter are cut again.
        const auto kept = std::find_if(next, before.end(), [&](const LaidDecal& laid) {
            return laid.Placement.Entity == decal.Entity;
        });
        const bool upToDate = kept != before.end() && kept->Placement == decal && kept->Fault == fault
            && std::ranges::equal(kept->Surfaces, receivers, {}, {}, &Receiver::State);
        changed = changed || !upToDate || kept != next;
        Laid.push_back(upToDate ? std::move(*kept) : Lay(decal, fault, receivers));
        if (kept != before.end())
            next = kept + 1;
    }
    changed = changed || next != before.end();
    return changed && RebuildLayers();
}

void LiveDecals::FindSurfacesNear(std::span<const DecalPlacement> decals, const BrushDrawSet& brushes,
                                  std::span<const ShownMesh> placed)
{
    std::vector<BoundsTreeItem> boxes;
    for (const DecalPlacement& decal : decals)
    {
        const Aabb3d bounds = BoundsInSurfaceSpace(decal.Box, Transform3f::Identity());
        boxes.push_back({ .Bounds = bounds, .Centre = decal.Box.Center });
    }
    if (SearchedBrushVersion == brushes.Version()
        && std::ranges::equal(boxes, SearchedDecalBounds, {}, &BoundsTreeItem::Bounds)
        && std::ranges::equal(placed, SearchedMeshBounds, {}, &ShownMesh::WorldBounds))
        return;
    SearchedBrushVersion = brushes.Version();
    SearchedDecalBounds.clear();
    for (const BoundsTreeItem& box : boxes)
        SearchedDecalBounds.push_back(box.Bounds);
    SearchedMeshBounds.clear();
    for (const ShownMesh& mesh : placed)
        SearchedMeshBounds.push_back(mesh.WorldBounds);

    BoundsTree byPlace;
    byPlace.Build(boxes);
    SurfacesNear.assign(decals.size(), {});
    const auto addToThoseItMeets = [&](const Aabb3d& bounds, const SurfaceAt& surface) {
        byPlace.VisitMeeting(bounds, [&](std::uint32_t decal) {
            if (boxes[decal].Bounds.Intersects(bounds))
                SurfacesNear[decal].push_back(surface);
        });
    };
    for (std::uint32_t entity = 0; entity < brushes.Entities().size(); ++entity)
        for (const BrushMeshRun& run : brushes.Entities()[entity].Runs)
            for (std::uint32_t i = run.FirstPlacement; i < run.FirstPlacement + run.PlacementCount; ++i)
                addToThoseItMeets(brushes.Entities()[entity].Placements[i].WorldBounds,
                                  BrushPieceAt{ .Entity = entity, .Mesh = run.MeshIndex, .Placement = i });
    for (std::size_t i = 0; i < placed.size(); ++i)
        addToThoseItMeets(placed[i].WorldBounds, i);
}

std::vector<LiveDecals::Receiver> LiveDecals::ReceiversAmong(std::span<const SurfaceAt> near,
                                                             const DecalPlacement& decal,
                                                             const EditorDocument& document,
                                                             const BrushDrawSet& brushes,
                                                             std::span<const ShownMesh> placed) const
{
    std::vector<Receiver> receivers;
    for (const SurfaceAt& at : near)
    {
        const BrushPieceAt* piece = std::get_if<BrushPieceAt>(&at);
        Receiver receiver = piece != nullptr ? ReceiverOf(*piece, document, brushes)
                                             : ReceiverOf(placed[std::get<std::size_t>(at)], document);
        if (receiver.Triangles != nullptr && receiver.State.Surface.Sections != 0
            && MayLieOn(decal, receiver.State.Surface))
            receivers.push_back(std::move(receiver));
    }
    std::ranges::sort(receivers, {}, [](const Receiver& receiver) { return receiver.State.Id; });
    return receivers;
}

LiveDecals::Receiver LiveDecals::ReceiverOf(const BrushPieceAt& piece, const EditorDocument& document,
                                            const BrushDrawSet& brushes) const
{
    const BrushDrawEntity& brush = brushes.Entities()[piece.Entity];
    const BrushDrawMesh& mesh = brush.Meshes[piece.Mesh];
    const bool isDrawnInGame = Admits(BrushRoleFilter::Solids, mesh.Role)
        && CookSettingsOf(document.GetRegistry().Components, brush.Key.Entity).VisibleInGame;
    return { .State = { .Id = { .Kind = ReceiverKind::Brush, .Entity = brush.Key.Entity, .Piece = piece.Placement },
                        .Surface = { .LocalBounds = mesh.LocalBounds,
                                      .ToWorld = brush.Placements[piece.Placement].ToWorld,
                                      .Sections =
                                          isDrawnInGame ? SectionsThatTakeDecals(mesh.Handle, mesh.SlotMaterials) : 0,
                                      .PlacedMesh = {},
                                      .MovedByPhysics = false },
                        .TrianglesKey = mesh.ContentHash,
                        .Reloads = 0 },
             .Triangles = mesh.Triangles.get() };
}

LiveDecals::Receiver LiveDecals::ReceiverOf(const ShownMesh& mesh, const EditorDocument& document) const
{
    const GpuStaticMesh* resident = Meshes.Get(mesh.Mesh);
    return { .State = { .Id = { .Kind = ReceiverKind::PlacedMesh, .Entity = mesh.Entity, .Piece = 0 },
                        .Surface = { .LocalBounds = resident != nullptr ? resident->LocalBounds : Aabb3d::Empty(),
                                      .ToWorld = mesh.ToWorld,
                                      .Sections =
                                          mesh.SectionMask & SectionsThatTakeDecals(mesh.Mesh, mesh.SlotMaterials),
                                      .PlacedMesh = mesh.Entity,
                                      .MovedByPhysics = IsMovedByPhysics(document, mesh.Entity) },
                        .TrianglesKey = mesh.Mesh.ToToken(),
                        .Reloads = Meshes.ReloadCount(mesh.Mesh) },
             .Triangles = Meshes.Triangles(mesh.Mesh) };
}

std::uint32_t LiveDecals::SectionsThatTakeDecals(StaticMeshHandle mesh,
                                                 std::span<const MaterialHandle> slotMaterials) const
{
    const GpuStaticMesh* resident = Meshes.Get(mesh);
    if (resident == nullptr)
        return 0;
    return SectionsWithout(*resident, slotMaterials, [&](MaterialHandle handle) {
        const Material* material = Materials.Get(handle);
        return !TakesDecals(AlphaModeOf(material),
                            material != nullptr ? Materials.Shaders().Get(material->Shader) : nullptr);
    });
}

LiveDecals::LaidDecal LiveDecals::Lay(const DecalPlacement& decal, DecalFault fault,
                                      std::span<const Receiver> receivers)
{
    LaidDecal laid{ .Placement = decal, .Fault = fault, .Surfaces = {}, .Pieces = {}, .CutNumber = 0 };
    if (receivers.empty())
        return laid;
    laid.CutNumber = ++Clips;
    for (std::size_t i = 0; i < receivers.size(); ++i)
    {
        laid.Surfaces.push_back(receivers[i].State);
        DecalGeometry geometry = CutOutOf(receivers[i].State.Surface, *receivers[i].Triangles, decal);
        if (!geometry.Indices.empty())
            laid.Pieces.push_back({ .On = i, .Geometry = std::move(geometry) });
    }
    return laid;
}

std::map<LiveDecals::ReceiverId, LiveDecals::ReceiverCuts> LiveDecals::CutsByReceiver() const
{
    std::map<ReceiverId, ReceiverCuts> byReceiver;
    for (const LaidDecal& laid : Laid)
        for (const CutPiece& piece : laid.Pieces)
        {
            const SurfaceState& on = laid.Surfaces[piece.On];
            ReceiverCuts& cuts = byReceiver[on.Id];
            cuts.ToWorld = on.Surface.ToWorld;
            cuts.Cuts.push_back({ .Decal = &laid.Placement, .Geometry = &piece.Geometry });
            cuts.CutNumbers.push_back(laid.CutNumber);
        }
    return byReceiver;
}

bool LiveDecals::RebuildLayers()
{
    const std::map<ReceiverId, ReceiverCuts> wanted = CutsByReceiver();
    bool brushDecalsChanged = false;
    std::erase_if(Drawn, [&](const auto& entry) {
        const auto& [id, drawn] = entry;
        const auto cuts = wanted.find(id);
        if (cuts != wanted.end() && cuts->second.CutNumbers == drawn.CutNumbers)
            return false;
        brushDecalsChanged = brushDecalsChanged || id.Kind == ReceiverKind::Brush;
        DestroyLayers(drawn);
        return true;
    });
    for (const auto& [id, cuts] : wanted)
    {
        if (Drawn.contains(id))
            continue;
        brushDecalsChanged = brushDecalsChanged || id.Kind == ReceiverKind::Brush;
        Drawn.emplace(id, BuildLayers(cuts));
    }
    return brushDecalsChanged;
}

LiveDecals::DrawnReceiver LiveDecals::BuildLayers(const ReceiverCuts& cuts)
{
    DrawnReceiver drawn{ .CutNumbers = cuts.CutNumbers, .ToWorld = cuts.ToWorld, .Layers = {} };
    for (const DecalMeshPart& part : MeshesOfDecals(cuts.Cuts))
    {
        Layer& layer = drawn.Layers.emplace_back();
        layer.Order = part.Order;
        layer.Mesh = Bakes.BakeMesh(part.Geometry);
        layer.WorldBounds = TransformAabb(part.Geometry.LocalBounds, cuts.ToWorld.ToMat4());
        for (const DecalPlacement* slot : part.Slots)
            layer.SlotMaterials.push_back(slot->Material);
    }
    return drawn;
}

void LiveDecals::DestroyLayers(const DrawnReceiver& drawn)
{
    for (const Layer& layer : drawn.Layers)
        Bakes.DestroyMesh(layer.Mesh);
}

void LiveDecals::EmitOnBrushes(RenderQueue& queue) const
{
    Emit(ReceiverKind::Brush, queue);
}

void LiveDecals::EmitOnPlacedMeshes(RenderQueue& queue) const
{
    Emit(ReceiverKind::PlacedMesh, queue);
}

void LiveDecals::Emit(ReceiverKind kind, RenderQueue& queue) const
{
    for (const auto& [id, drawn] : Drawn)
        for (const Layer& layer : drawn.Layers)
        {
            const GpuStaticMesh* mesh = Meshes.Get(layer.Mesh);
            if (id.Kind != kind || mesh == nullptr)
                continue;
            MeshDrawInstance instance;
            instance.Mesh = layer.Mesh;
            instance.WorldMatrix = drawn.ToWorld.ToMat4();
            instance.WorldBounds = layer.WorldBounds;
            instance.DecalOrder = layer.Order;
            EmitMeshSections(instance, *mesh, layer.SlotMaterials, Materials, queue);
        }
}
