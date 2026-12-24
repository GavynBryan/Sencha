#pragma once

#include <anim/AnimPoseState.h>
#include <anim/AnimTypes.h>
#include <anim/Skeleton.h>
#include <anim/SkeletonHandle.h>
#include <ecs/EntityId.h>
#include <math/Mat.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <span>
#include <vector>

// A decaying joint offset: translation along Direction and rotation about Axis,
// each a quintic from Distance or Angle and its speed to rest after its own seconds.
struct AnimJointOffset
{
    Vec3d Direction{};
    float Distance = 0.0f;
    float Speed = 0.0f;
    float Seconds = 0.0f;
    Vec3d Axis{};
    float Angle = 0.0f;
    float AngularSpeed = 0.0f;
    float AngleSeconds = 0.0f;
};

// A pose on its last two ticks, each joint local to its parent.
struct AnimTickPoses
{
    std::vector<Transform3f> Current;
    std::vector<Transform3f> Previous;
    // Current's tick; Previous, when HasPrevious, is the tick before.
    AnimTick Tick = 0;
    bool HasCurrent = false;
    bool HasPrevious = false;

    // Allocates only when the joint count grows.
    void Advance(std::span<const Transform3f> pose, AnimTick now);
};

// A slot's pose as it is presented: model space, between its last two ticks.
// Derived on first request and kept until the pose or the blend changes.
struct AnimPresentedPose
{
    std::vector<Mat4> Model;
    std::uint64_t Revision = 0;
    float Alpha = 0.0f;
    bool Built = false;
};

// Slots are assigned and shaped on the owner thread. The pose pass then writes each
// slot from one job, never resizing, so jobs over different entities share nothing.
class AnimPosePool
{
public:
    struct Slot
    {
        // Only the entity a slot was assigned to reads or releases it: pose state
        // copied onto another entity names a slot that is not that entity's.
        EntityId Owner;
        // What a renderer checks its mesh skins against before drawing.
        SkeletonHandle Skeleton;
        std::uint32_t Joints = 0;
        std::uint32_t Layers = 0;
        // One per layer the rig has.
        std::vector<AnimLayerPose> LayerStates;
        // Layers x Joints, layer-major.
        std::vector<AnimJointOffset> Offsets;
        // Only where asked for: the runtime's layer poses last one evaluation, in scratch.
        std::vector<Transform3f> LayerPoses;
        // What the simulation reads: the same with a window and without one.
        AnimTickPoses Simulated;
        // Simulated with the presentation layers over it; never filled where none play.
        AnimTickPoses WithPresentation;
        // Moves whenever a pose or the shape changes.
        std::uint64_t Revision = 0;
        // A cache over the pose, so readers of a const pool may fill it.
        mutable AnimPresentedPose Presented;
        bool Live = false;

        // Clears the slot when the shape changes.
        void Shape(std::uint32_t joints, std::uint32_t layers, bool retainLayerPoses = false);

        // The pose drawing reads.
        [[nodiscard]] const AnimTickPoses& Drawn() const;

        // The drawn pose in model space, `alpha` of the way from its last tick to this
        // one, built at most once per pose and blend. A skinned palette and anything
        // placed on a joint read this one result. Owner thread.
        [[nodiscard]] std::span<const Mat4> PresentedModel(const SkeletonData& skeleton, float alpha) const;

        [[nodiscard]] std::span<AnimJointOffset> LayerOffsets(std::size_t layer)
        {
            return std::span(Offsets).subspan(layer * Joints, Joints);
        }
        [[nodiscard]] std::span<Transform3f> LayerPose(std::size_t layer)
        {
            return std::span(LayerPoses).subspan(layer * Joints, Joints);
        }
        [[nodiscard]] std::span<const Transform3f> LayerPose(std::size_t layer) const
        {
            return std::span(LayerPoses).subspan(layer * Joints, Joints);
        }
    };

    // Empty until shaped. The handle is the slot index plus one.
    [[nodiscard]] std::uint32_t Allocate(EntityId owner);
    void Release(std::uint32_t handle, EntityId owner);

    // Null unless `handle` names a live slot assigned to `owner`.
    [[nodiscard]] Slot* Find(std::uint32_t handle, EntityId owner);
    [[nodiscard]] const Slot* Find(std::uint32_t handle, EntityId owner) const;
    [[nodiscard]] std::size_t LiveCount() const { return Slots.size() - Free.size(); }

    // Keep each layer's own pose past its evaluation, for a tool that shows them.
    bool RetainLayerPoses = false;

private:
    std::vector<Slot> Slots;
    std::vector<std::uint32_t> Free;
};
