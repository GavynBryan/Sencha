#pragma once

#include <anim/AnimPosePool.h>
#include <anim/Skeleton.h>
#include <assets/skinned_mesh/SkinnedMeshData.h>
#include <assets/static_mesh/MeshGeometry.h>
#include <math/Mat.h>
#include <math/geometry/3d/Aabb3d.h>

#include <cstdint>
#include <span>
#include <vector>

// The box, in one joint's own space, of every vertex that joint moves.
struct SkinnedJointBox
{
    std::uint32_t Joint = 0;
    Aabb3d Box;
    // From the joint to the box's farthest corner.
    float Reach = 0.0f;
};

// One box per joint that moves a vertex, so at most kMaxSkeletonJoints of them.
[[nodiscard]] std::vector<SkinnedJointBox> BuildSkinnedJointBoxes(std::span<const StaticMeshVertex> vertices,
                                                                  std::span<const MeshSkinInfluence> influences,
                                                                  const SkeletonData& skeleton);

// Holds every vertex under a model-space pose: a blended vertex lies between where its
// joints would each put it, and each of those is inside that joint's box.
[[nodiscard]] Aabb3d PosedMeshBounds(std::span<const SkinnedJointBox> boxes, std::span<const Mat4> jointModel);

// How far any vertex gets from the mesh's origin anywhere between the pose's two ticks.
// Far cheaper than the bounds, which need the blended pose in model space.
[[nodiscard]] float PosedMeshReach(std::span<const SkinnedJointBox> boxes, const SkeletonData& skeleton,
                                   const AnimTickPoses& pose);
