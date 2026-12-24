#pragma once

#include <ecs/CachedQuery.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/DecalClip.h>
#include <render/StaticMeshComponent.h>
#include <render/static_mesh/StaticMeshHandle.h>
#include <world/transform/TransformComponents.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class MaterialCache;
class MaterialSetCache;
class SkeletonCache;
class SkinnedMeshCache;
class StaticMeshCache;
class World;
struct StraddlingMesh;

// What the world holds that a mark can land on: read, never kept.
struct MarkSurroundings
{
    const World& Entities;
    const StaticMeshCache& Meshes;
    const MaterialCache& Materials;
    const MaterialSetCache& MaterialSets;
    // Optional: without it, no character is known to be in the way of a mark.
    const SkinnedMeshCache* SkinnedMeshes = nullptr;
    // Optional: without it, a character is taken to stand at rest.
    const SkeletonCache* Skeletons = nullptr;
    // The meshes half way through a link this frame.
    std::span<const StraddlingMesh> Straddling{};
};

// A mesh in the world that takes marks, as docs/renderer/decals.md says which do.
struct MarkReceiver
{
    EntityId Entity;
    StaticMeshHandle Mesh;
    Transform3f ToWorld = Transform3f::Identity();
    std::uint32_t Sections = 0; // that take decals, one bit each, never none
    // Where its other half stands, beyond the link it is half way through.
    bool BeyondLink = false;
};

struct StillMesh
{
    MarkReceiver Receiver;
    Aabb3d WorldBounds = Aabb3d::Empty();
};

// Every receiver that physics does not move and that reaches into one of `boxes`, in one walk for them all.
class StillMeshSearch
{
public:
    void Find(const MarkSurroundings& around, std::span<const DecalBox> boxes, std::vector<StillMesh>& found);

private:
    CachedQuery<Query<Read<StaticMeshComponent>, Read<WorldTransform>>> StaticMeshes;
    std::vector<Aabb3d> BoxBounds;
};

// The meshes a mark on a target may land on: the target's and those of what is attached to it.
struct MeshesOfTarget
{
    // The mark lands on one of Receivers or on nothing. False when nothing was struck, or a thing with no mesh.
    bool OnlyThese = false;
    std::vector<MarkReceiver> Receivers;
};

// A point inside the bounds of a skinned mesh of the target struck the character and not what it carries, so nothing
// takes the mark.
[[nodiscard]] MeshesOfTarget FindMeshesOfTarget(const MarkSurroundings& around, EntityId target, const Vec3d& point);

// The box moved to the nearest point of the receivers that faces it, with those of them that are on that point's side
// of a link; none when that point is a metre away or more.
struct BoxOnTarget
{
    DecalBox Box;
    std::vector<MarkReceiver> Receivers;
};
inline constexpr float kFarthestMarkFromTarget = 1.0f;
[[nodiscard]] std::optional<BoxOnTarget> MoveBoxOntoTarget(const MarkSurroundings& around, const DecalBox& box,
                                                           std::span<const MarkReceiver> receivers);
