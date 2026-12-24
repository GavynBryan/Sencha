#include <render/skinned_mesh/SkinnedMeshBounds.h>

#include <math/LargestAxis.h>
#include <math/geometry/3d/AabbTransform.h>

#include <algorithm>
#include <array>
#include <cassert>

namespace
{
    // A joint no farther than Distance from the mesh's origin, scaling what hangs from
    // it by no more than Scale.
    struct JointReach
    {
        float Distance = 0.0f;
        float Scale = 1.0f;
    };
}

std::vector<SkinnedJointBox> BuildSkinnedJointBoxes(std::span<const StaticMeshVertex> vertices,
                                                    std::span<const MeshSkinInfluence> influences,
                                                    const SkeletonData& skeleton)
{
    assert(vertices.size() == influences.size());
    std::vector<Aabb3d> byJoint(skeleton.Joints.size(), Aabb3d::Empty());
    for (std::size_t v = 0; v < vertices.size(); ++v)
        for (std::size_t i = 0; i < std::size(influences[v].Joints); ++i)
        {
            if (influences[v].Weights[i] == 0)
                continue;
            const std::uint16_t joint = influences[v].Joints[i];
            byJoint[joint].ExpandToInclude(skeleton.Joints[joint].InverseBind.TransformPoint(vertices[v].Position));
        }

    std::vector<SkinnedJointBox> boxes;
    for (std::uint32_t joint = 0; joint < byJoint.size(); ++joint)
        if (byJoint[joint].IsValid())
            boxes.push_back(SkinnedJointBox{ joint, byJoint[joint], byJoint[joint].ReachFromOrigin() });
    boxes.shrink_to_fit();
    return boxes;
}

Aabb3d PosedMeshBounds(std::span<const SkinnedJointBox> boxes, std::span<const Mat4> jointModel)
{
    Aabb3d bounds = Aabb3d::Empty();
    for (const SkinnedJointBox& box : boxes)
        bounds.ExpandToInclude(TransformAabb(box.Box, jointModel[box.Joint]));
    return bounds;
}

float PosedMeshReach(std::span<const SkinnedJointBox> boxes, const SkeletonData& skeleton, const AnimTickPoses& pose)
{
    const std::size_t joints = skeleton.Joints.size();
    assert(joints <= kMaxSkeletonJoints && pose.Current.size() == joints);
    // Not cleared: parents come before children, so each is written before it is read.
    std::array<JointReach, kMaxSkeletonJoints> reaches;
    for (std::size_t j = 0; j < joints; ++j)
    {
        // Blending two ticks lands between them, never farther out than both.
        float distance = pose.Current[j].Position.Magnitude();
        float scale = LargestAxis(pose.Current[j].Scale);
        if (pose.HasPrevious)
        {
            distance = std::max(distance, pose.Previous[j].Position.Magnitude());
            scale = std::max(scale, LargestAxis(pose.Previous[j].Scale));
        }
        const std::int32_t parent = skeleton.Joints[j].ParentIndex;
        const JointReach base = parent < 0 ? JointReach{} : reaches[static_cast<std::size_t>(parent)];
        reaches[j] = JointReach{ base.Distance + base.Scale * distance, base.Scale * scale };
    }

    float reach = 0.0f;
    for (const SkinnedJointBox& box : boxes)
        reach = std::max(reach, reaches[box.Joint].Distance + reaches[box.Joint].Scale * box.Reach);
    return reach;
}
