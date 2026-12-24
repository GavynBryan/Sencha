#pragma once

#include "document/DecalPlacement.h"
#include "document/DecalReceiver.h"

#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/DecalClip.h>
#include <render/static_mesh/StaticMeshHandle.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <variant>
#include <vector>

class BrushBakeCache;
class BrushDrawSet;
class EditorDocument;
class MaterialCache;
class MeshTriangles;
class RenderQueue;
class StaticMeshCache;

// A placed mesh the solid view draws this frame.
struct ShownMesh
{
    EntityId Entity;
    StaticMeshHandle Mesh;
    std::span<const MaterialHandle> SlotMaterials;
    std::uint32_t SectionMask = 0;
    Transform3f ToWorld = Transform3f::Identity();
    Aabb3d WorldBounds = Aabb3d::Empty();
};

// The open document's decals, cut from what its solid view shows by the cook's own rules (DecalReceiver.h). A decal
// is cut again only when it, or something inside its box, changed: docs/renderer/decals.md, "In Kyusu's viewports".
class LiveDecals
{
public:
    LiveDecals(BrushBakeCache& bakes, const StaticMeshCache& meshes, const MaterialCache& materials);
    ~LiveDecals();

    LiveDecals(const LiveDecals&) = delete;
    LiveDecals& operator=(const LiveDecals&) = delete;

    // Once a frame, after `brushes` is refreshed. `decals` is VisibleDecalsOf(document) and any not placed yet, and
    // `placed` lives until this returns. Returns whether what to draw on the brushes changed.
    bool Refresh(const EditorDocument& document, std::span<const DecalPlacement> decals, const BrushDrawSet& brushes,
                 std::span<const ShownMesh> placed);

    void EmitOnBrushes(RenderQueue& queue) const;
    void EmitOnPlacedMeshes(RenderQueue& queue) const;

    [[nodiscard]] std::size_t ClipCount() const { return Clips; } // decals cut so far, each time counted

private:
    enum class ReceiverKind : std::uint8_t
    {
        Brush,
        PlacedMesh,
    };

    struct ReceiverId
    {
        ReceiverKind Kind = ReceiverKind::Brush;
        EntityId Entity;
        std::uint32_t Piece = 0; // of a brush: its place among the entity's placements

        friend auto operator<=>(const ReceiverId&, const ReceiverId&) = default;
    };

    // All that a cut follows from but the decal.
    struct SurfaceState
    {
        ReceiverId Id;
        DecalReceiver Surface;
        std::uint64_t TrianglesKey = 0; // a brush's content hash, or a mesh's handle
        std::uint32_t Reloads = 0; // of that mesh

        friend bool operator==(const SurfaceState&, const SurfaceState&) = default;
    };

    struct Receiver
    {
        SurfaceState State;
        const MeshTriangles* Triangles = nullptr;
    };

    // Where a surface is this frame: a brush's piece in the draw set, or a placed mesh by its place in the list.
    struct BrushPieceAt
    {
        std::uint32_t Entity = 0;
        std::uint32_t Mesh = 0;
        std::uint32_t Placement = 0;
    };
    using SurfaceAt = std::variant<BrushPieceAt, std::size_t>;

    struct CutPiece
    {
        std::size_t On = 0; // index into LaidDecal::Surfaces
        DecalGeometry Geometry;
    };

    struct LaidDecal
    {
        DecalPlacement Placement;
        DecalFault Fault = DecalFault::None;
        std::vector<SurfaceState> Surfaces; // all it may lie on, whether or not it does
        std::vector<CutPiece> Pieces;
        std::size_t CutNumber = 0; // of the last time it was cut; no two cuts share one
    };

    struct ReceiverCuts
    {
        Transform3f ToWorld = Transform3f::Identity();
        std::vector<DecalCut> Cuts;
        std::vector<std::size_t> CutNumbers;
    };

    // The decals of one order on one receiver.
    struct Layer
    {
        std::int32_t Order = 0;
        StaticMeshHandle Mesh;
        std::vector<MaterialHandle> SlotMaterials;
        Aabb3d WorldBounds = Aabb3d::Empty();
    };
    struct DrawnReceiver
    {
        std::vector<std::size_t> CutNumbers; // of what the layers were made from
        Transform3f ToWorld = Transform3f::Identity();
        std::vector<Layer> Layers;
    };

    // Brings SurfacesNear up to date: walks every surface, but only after the brushes, a decal's box or a placed
    // mesh's bounds changed.
    void FindSurfacesNear(std::span<const DecalPlacement> decals, const BrushDrawSet& brushes,
                          std::span<const ShownMesh> placed);
    // Those of `near` that the decal may lie on, ordered by ReceiverId.
    [[nodiscard]] std::vector<Receiver> ReceiversAmong(std::span<const SurfaceAt> near, const DecalPlacement& decal,
                                                       const EditorDocument& document, const BrushDrawSet& brushes,
                                                       std::span<const ShownMesh> placed) const;
    [[nodiscard]] Receiver ReceiverOf(const BrushPieceAt& piece, const EditorDocument& document,
                                      const BrushDrawSet& brushes) const;
    [[nodiscard]] Receiver ReceiverOf(const ShownMesh& mesh, const EditorDocument& document) const;
    [[nodiscard]] std::uint32_t SectionsThatTakeDecals(StaticMeshHandle mesh,
                                                       std::span<const MaterialHandle> slotMaterials) const;
    [[nodiscard]] LaidDecal Lay(const DecalPlacement& decal, DecalFault fault, std::span<const Receiver> receivers);

    // Makes the meshes of each receiver whose cuts changed. Returns whether a brush was among them.
    bool RebuildLayers();
    [[nodiscard]] std::map<ReceiverId, ReceiverCuts> CutsByReceiver() const;
    [[nodiscard]] DrawnReceiver BuildLayers(const ReceiverCuts& cuts);
    void DestroyLayers(const DrawnReceiver& drawn);
    void Emit(ReceiverKind kind, RenderQueue& queue) const;

    BrushBakeCache& Bakes;
    const StaticMeshCache& Meshes;
    const MaterialCache& Materials;

    // For each decal, the surfaces whose world bounds its box's meet, and what that was found from.
    std::vector<std::vector<SurfaceAt>> SurfacesNear;
    std::optional<std::uint64_t> SearchedBrushVersion;
    std::vector<Aabb3d> SearchedDecalBounds;
    std::vector<Aabb3d> SearchedMeshBounds;

    std::vector<LaidDecal> Laid; // in document order
    std::map<ReceiverId, DrawnReceiver> Drawn;
    std::size_t Clips = 0;
};
