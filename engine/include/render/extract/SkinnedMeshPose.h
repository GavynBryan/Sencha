#pragma once

#include <anim/AnimPosePool.h>
#include <anim/Skeleton.h>
#include <anim/SkeletonHandle.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/Transform3d.h>
#include <render/skinned_mesh/SkinnedMeshHandle.h>

#include <cstddef>
#include <cstdint>
#include <optional>

class SkeletonCache;
class SkinnedMeshCache;
class World;
struct Frustum;

enum class SkinnedPoseMatch : std::uint8_t
{
    // No pose yet, or no rig: the mesh draws at bind.
    Unposed,
    Posed,
    // The rig poses a skeleton the mesh does not skin; the mesh draws at bind.
    OtherSkeleton,
};

[[nodiscard]] SkinnedPoseMatch MatchSkinnedPose(const AnimPosePool::Slot* pose, SkeletonHandle meshSkeleton,
                                                std::size_t meshJoints);

// The pose an entity's skinned mesh is drawn in. Null Skeleton when the mesh cannot be
// posed at all.
struct SkinnedMeshPose
{
    const SkeletonData* Skeleton = nullptr;
    const AnimPosePool::Slot* Slot = nullptr;
    SkinnedPoseMatch Match = SkinnedPoseMatch::Unposed;
};

[[nodiscard]] SkinnedMeshPose SkinnedMeshPoseOf(const World& world, EntityId entity, SkinnedMeshHandle mesh,
                                                const SkinnedMeshCache& meshes, const SkeletonCache* skeletons);

// The bounds a skinned mesh is culled, outlined, cut and marked by, in its own space: the boxes
// of its joints as drawn at `poseAlpha`, or its rest bounds while unposed. `mesh` is resident.
[[nodiscard]] Aabb3d SkinnedMeshLocalBounds(const SkinnedMeshPose& pose, SkinnedMeshHandle mesh,
                                            const SkinnedMeshCache& meshes, float poseAlpha);

// Those bounds in the world, or nothing when they are out of view. A mesh whose reach is
// out of view is answered without posing it (docs/renderer/constraints.md).
[[nodiscard]] std::optional<Aabb3d> SkinnedMeshBoundsInView(const SkinnedMeshPose& pose, SkinnedMeshHandle mesh,
                                                            const SkinnedMeshCache& meshes, float poseAlpha,
                                                            const Transform3f& placed, const Mat4& world,
                                                            const Frustum& frustum);
