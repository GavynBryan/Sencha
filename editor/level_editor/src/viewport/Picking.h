#pragma once

#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Ray3d.h>
#include "meshedit/MeshElementKind.h"
#include "selection/SelectableRef.h"

#include <math/Vec.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

struct EditorViewport;
struct GridSettings;
struct GridPlane;
class EditorScene;

enum class BrushPickMode : uint8_t
{
    EntityOnly = 0,
    FacePreferred = 1,
    FaceOnly = 2,
    EdgeOnly = 3,
    VertexOnly = 4,
};

struct BrushPickRequest
{
    BrushPickMode Mode = BrushPickMode::EntityOnly;
    // When valid, only this entity is considered (the rest of the scene is ignored,
    // not just filtered out after, so an occluding brush can't block it). The
    // element edit modes lock picking to the brush being edited.
    EntityId RestrictTo = {};
    // The body being edited: where two candidates tie (a cutter's edge on its
    // target's), its element wins.
    EntityId Prefer = {};
};

// Nearest ray/brush-surface intersection: the world hit point, that face's
// world-space normal, and the brush it belongs to (a space, for a generated wall).
struct SurfaceHit
{
    Vec3d Point = {};
    Vec3d Normal = {};
    EntityId Entity = {};
    float Distance = 0.0f; // along the ray
};

// Where a ray first meets an entity's collider.
struct BodyHit
{
    Vec3d Point = {};
    Vec3d Normal = {}; // the way the surface faces there
    EntityId Entity = {};
    float Distance = 0.0f; // along the ray
};

// Nearest ray/face intersection: intersects the face plane and tests the hit for
// containment in the loop, rather than fanning the loop into triangles.
//
// Rendering needs triangles; picking needs containment, and the two answers
// differ for a concave face -- which is what a face becomes as soon as a carve
// lands flush against one of its boundaries. `outDistance` is in units of
// `ray.Direction` and is written only on a hit. The face boundary counts as a
// hit, so a click exactly on a shared edge still selects.
[[nodiscard]] bool IntersectRayFacePolygon(const Ray3d& ray, std::span<const Vec3d> corners,
                                           float& outDistance);

// Slab test: true when the ray meets `box` at some t >= 0, with `outNear` the
// entry distance (0 when the origin is inside). The reject every brush pick
// runs before it builds a piece's faces.
[[nodiscard]] bool IntersectRayAabb(const Ray3d& ray, const Aabb3d& box, float& outNear);

// The nearest visible solid brush surface along `ray` within `maxDistance`:
// what a pointer pick finds under the cursor, and what an editor measurement
// finds in any direction. Locked brushes are still geometry unless `skipLocked`.
[[nodiscard]] std::optional<SurfaceHit> CastRayAgainstBrushes(const EditorScene& scene,
                                                              const Ray3d& ray, float maxDistance,
                                                              bool skipLocked);

// What a pointer picks with in an element edit mode (Object->EntityOnly,
// Vertex->VertexOnly, ...), preferring the body of the selection's primary.
[[nodiscard]] BrushPickRequest EditModePickRequest(MeshElementKind kind, const SelectableRef& primary);

class PickingService
{
public:
    // What stands for an entity without a shape of its own under the pointer
    // at a point of a viewport, and how far along the ray through it.
    using EntityProxyProvider = std::function<std::optional<std::pair<SelectableRef, float>>(
        const EditorViewport&, Vec2d, const Ray3d&, const EditorScene&)>;

    // Entities the views leave undrawn though they are visible in the scene: a
    // pointer passes through what it cannot show.
    using UndrawnQuery = std::function<bool(const EditorScene&, EntityId)>;

    void SetEntityProxyProvider(EntityProxyProvider provider)
    {
        ProxyProvider = std::move(provider);
    }
    void SetUndrawnQuery(UndrawnQuery query) { Undrawn = std::move(query); }
    [[nodiscard]] SelectableRef Pick(const EditorViewport& viewport,
                                     Vec2d point,
                                     const EditorScene& scene,
                                     BrushPickRequest request = {}) const;
    [[nodiscard]] std::optional<Vec3d> ProjectPointToGrid(const EditorViewport& viewport,
                                                          Vec2d point,
                                                          const GridSettings& settings) const;
    // Ray/plane intersection snapped on the given plane (which carries its own
    // origin, axes, spacing and snap-enable). ProjectPointToGrid is this against
    // the viewport's orientation grid.
    [[nodiscard]] std::optional<Vec3d> ProjectPointToPlane(const EditorViewport& viewport,
                                                           Vec2d point,
                                                           const GridPlane& plane) const;
    // Nearest brush surface under the cursor (visible, unlocked brushes), or
    // nullopt if the ray misses every brush.
    [[nodiscard]] std::optional<SurfaceHit> PickSurface(const EditorViewport& viewport,
                                                        Vec2d point,
                                                        const EditorScene& scene) const;
    // Nearest authored collider under the cursor within the distance PickSurface
    // sees, by its real shape. A sensor is passed through, and a brush is met by
    // its surface, in PickSurface.
    [[nodiscard]] std::optional<BodyHit> PickBody(const EditorViewport& viewport,
                                                  Vec2d point,
                                                  const EditorScene& scene) const;

    // Rubber-band selection: every element of the given mode whose projection
    // falls in the screen rectangle. Entities by projected-bounds overlap;
    // vertices/edges/faces by projected point (position/midpoint/center) inside.
    [[nodiscard]] std::vector<SelectableRef> PickInRect(const EditorViewport& viewport,
                                                        Vec2d rectMin,
                                                        Vec2d rectMax,
                                                        const EditorScene& scene,
                                                        MeshElementKind mode) const;

    // The edge to seed loop selection from under the cursor. In Edge mode the
    // nearest edge (same as PickEdge); in Face mode the edge of the ray-picked face
    // that is nearest the cursor in screen space (so the face strip follows the side
    // the cursor leans toward, anywhere on the face). Invalid ref if nothing is hit
    // or the mode is not Edge/Face.
    [[nodiscard]] SelectableRef PickLoopSeedEdge(const EditorViewport& viewport,
                                                 Vec2d point,
                                                 const EditorScene& scene,
                                                 MeshElementKind mode,
                                                 EntityId restrictTo = {}) const;

private:
    struct PickCandidate
    {
        SelectableRef Ref = {};
        float Distance = 0.0f;
        uint8_t Priority = 0;
        bool Preferred = false;
    };

    [[nodiscard]] SelectableRef PickBrushElement(const EditorViewport& viewport,
                                                 Vec2d point,
                                                 const EditorScene& scene,
                                                 BrushPickRequest request) const;
    [[nodiscard]] static bool AllowsEntities(BrushPickRequest request);
    [[nodiscard]] static bool AllowsFaces(BrushPickRequest request);
    [[nodiscard]] static uint8_t PriorityFor(BrushPickRequest request, SelectableKind kind);
    [[nodiscard]] static bool IsBetterCandidate(const PickCandidate& candidate,
                                                const PickCandidate& best,
                                                bool hasBest);

    // Screen-space picking for edge/vertex modes: project mesh elements to the
    // viewport and select the nearest within a pixel threshold, breaking ties by
    // depth under the cursor, then by request.Prefer.
    [[nodiscard]] SelectableRef PickEdge(const EditorViewport& viewport,
                                         Vec2d point,
                                         const EditorScene& scene,
                                         BrushPickRequest request) const;
    [[nodiscard]] SelectableRef PickVertex(const EditorViewport& viewport,
                                           Vec2d point,
                                           const EditorScene& scene,
                                           BrushPickRequest request) const;

    [[nodiscard]] Ray3d BuildRay(const EditorViewport& viewport, Vec2d point) const;

    // Whether a pointer can land on the entity: visible, unlocked and drawn.
    [[nodiscard]] bool IsPickable(const EditorScene& scene, EntityId entity) const;

    EntityProxyProvider ProxyProvider;
    UndrawnQuery        Undrawn;
};
