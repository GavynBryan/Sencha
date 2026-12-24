#include <render/extract/SkinnedMeshPose.h>

#include <anim/AnimPoseState.h>
#include <anim/SkeletonCache.h>
#include <ecs/World.h>
#include <math/LargestAxis.h>
#include <math/geometry/3d/AabbTransform.h>
#include <math/geometry/3d/Frustum.h>
#include <render/skinned_mesh/SkinnedMeshBounds.h>
#include <render/skinned_mesh/SkinnedMeshCache.h>

SkinnedPoseMatch MatchSkinnedPose(const AnimPosePool::Slot* pose, SkeletonHandle meshSkeleton, std::size_t meshJoints)
{
    if (pose == nullptr || !pose->Simulated.HasCurrent)
        return SkinnedPoseMatch::Unposed;
    return pose->Skeleton == meshSkeleton && pose->Simulated.Current.size() == meshJoints
             ? SkinnedPoseMatch::Posed
             : SkinnedPoseMatch::OtherSkeleton;
}

SkinnedMeshPose SkinnedMeshPoseOf(const World& world, EntityId entity, SkinnedMeshHandle mesh,
                                  const SkinnedMeshCache& meshes, const SkeletonCache* skeletons)
{
    SkinnedMeshPose pose;
    const MeshSkinning* skinning = meshes.GetSkinning(mesh);
    const SkeletonHandle skeletonHandle = meshes.GetSkeletonHandle(mesh);
    const SkeletonData* skeleton = skeletons != nullptr ? skeletons->Get(skeletonHandle) : nullptr;
    if (skinning == nullptr || skeleton == nullptr || skeleton->Joints.size() != skinning->JointCount)
        return pose;
    pose.Skeleton = skeleton;

    const AnimPosePool* pool = world.TryGetResource<AnimPosePool>();
    const AnimPoseState* state = pool != nullptr ? world.TryGetIfRegistered<AnimPoseState>(entity) : nullptr;
    pose.Slot = state != nullptr ? pool->Find(state->Slot, entity) : nullptr;
    pose.Match = MatchSkinnedPose(pose.Slot, skeletonHandle, skeleton->Joints.size());
    return pose;
}

Aabb3d SkinnedMeshLocalBounds(const SkinnedMeshPose& pose, SkinnedMeshHandle mesh, const SkinnedMeshCache& meshes,
                              float poseAlpha)
{
    const std::span<const SkinnedJointBox> boxes = meshes.GetJointBoxes(mesh);
    if (pose.Match != SkinnedPoseMatch::Posed || boxes.empty())
        return meshes.Get(mesh)->LocalBounds;
    return PosedMeshBounds(boxes, pose.Slot->PresentedModel(*pose.Skeleton, poseAlpha));
}

std::optional<Aabb3d> SkinnedMeshBoundsInView(const SkinnedMeshPose& pose, SkinnedMeshHandle mesh,
                                              const SkinnedMeshCache& meshes, float poseAlpha,
                                              const Transform3f& placed, const Mat4& world, const Frustum& frustum)
{
    if (const std::span<const SkinnedJointBox> boxes = meshes.GetJointBoxes(mesh);
        pose.Match == SkinnedPoseMatch::Posed && !boxes.empty())
    {
        const float reach = LargestAxis(placed.Scale) * PosedMeshReach(boxes, *pose.Skeleton, pose.Slot->Drawn());
        if (!frustum.IntersectsSphere(Sphere(placed.Position, reach)))
            return std::nullopt;
    }
    const Aabb3d bounds = TransformAabb(SkinnedMeshLocalBounds(pose, mesh, meshes, poseAlpha), world);
    return frustum.IntersectsAabb(bounds) ? std::optional(bounds) : std::nullopt;
}
