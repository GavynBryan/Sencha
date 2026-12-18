#pragma once

#include <camera/CameraEffectTiming.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>

#include <cstdint>
#include <optional>
#include <vector>

class World;
struct PresentationSample;

struct CameraRightingSettings
{
    // How long a view takes to come upright; zero rights it at once.
    float Seconds = 0.3f;
};

// How a view stands off the upright view it settles to.
struct ViewLean
{
    // World metres from the upright eye.
    Vec3d Offset = Vec3d::Zero();
    // From the upright view, in the view's own space.
    Quatf Turn = Quatf::Identity();

    [[nodiscard]] bool IsSettled() const { return Offset == Vec3d::Zero() && Turn == Quatf::Identity(); }
};

// A rig crossing a link, as far as its view is concerned.
struct RigCrossing
{
    // The rig's rotation in the space it left.
    Quatf RigRotationBefore = Quatf::Identity();
    // The link's rotation, from the space the rig left to the space it entered.
    Quatf LinkRotation = Quatf::Identity();
    // What turned the rig's rotation in crossing: the link's, unless the rig was kept standing.
    Quatf RigTurn = Quatf::Identity();
    // How far standing up moved the rig compared with the link's own mapping.
    Vec3d RigShift = Vec3d::Zero();
};

// The lean of a view that crossed the link along with its rig, off the view standing where it
// is placed on the rig. `before` is the lean the view already had on entering the link.
[[nodiscard]] ViewLean LeanAfterCrossing(const RigCrossing& crossing, const Transform3f& viewInRig,
                                         const ViewLean& before);

// What is left of `lean` after `elapsed` of `seconds`: the turn by the shortest way and the
// offset in a straight line, both on one smoothstep.
[[nodiscard]] ViewLean EaseLean(const ViewLean& lean, double elapsed, double seconds);

// `pose` moved and turned by `lean`.
[[nodiscard]] Transform3f LeanedPose(const Transform3f& pose, const ViewLean& lean);

// A World resource, local to this machine and never replicated: a view whose rig crossed
// a link that tilts world up, easing from where the link carried it to upright
// (docs/gameplay/camera.md, "Righting").
class CameraRightingState
{
public:
    CameraRightingSettings Settings;

    // Follows the RelocationSerial of the camera's rig, as it is drawn.
    void Update(const World& world, EntityId camera, const CameraEffectClock& now);
    void Clear();

    // This frame's lean for `camera`; settled for any other camera.
    [[nodiscard]] ViewLean LeanFor(EntityId camera) const;

private:
    struct Easing
    {
        ViewLean AtCrossing;
        double StartSeconds = 0.0;
        // The rig's serial from which the lean is drawn; unread once it is the one drawn.
        std::uint32_t Serial = 0;
    };

    struct TimedCrossing
    {
        RigCrossing Crossing;
        double Seconds = 0.0;
    };

    [[nodiscard]] bool Followable(const World& world, EntityId camera) const;
    void RestartUnlessContinued(const World& world, const PresentationSample& drawn, EntityId camera,
                                const CameraEffectClock& now);
    void FollowCrossings(const World& world, std::uint32_t drawnSerial, const CameraEffectClock& now);
    [[nodiscard]] bool CanReadCrossing(const World& world, std::uint32_t serial, std::uint32_t drawnSerial) const;
    [[nodiscard]] std::optional<TimedCrossing> CrossingThatReached(const World& world, std::uint32_t serial,
                                                                   const CameraEffectClock& now) const;
    void QueueCrossing(const TimedCrossing& crossed, std::uint32_t serial);
    void ShowLatestDrawnEasing(std::uint32_t drawnSerial, const Quatf& viewRotationInRig);
    void RememberPlaceOnRig(const Transform3f& rig, const Transform3f& viewInRig);
    [[nodiscard]] ViewLean LeanDrawnAt(const World& world, const CameraEffectClock& now);
    void ForgetEasings(std::uint32_t followedSerial);

    ViewLean Presented;
    EntityId Camera;
    EntityId Rig;
    // The rig's serial up to which its crossings are followed.
    std::uint32_t FollowedSerial = 0;
    // Held while the rig is drawn before a followed crossing, so they stay what they were drawn as.
    Transform3f ViewInRigLastFrame = Transform3f::Identity();
    Quatf RigRotationLastFrame = Quatf::Identity();
    // In crossing order. The first is the lean being drawn, a settled one when there is none; the
    // rest wait for the rig to be drawn past their crossing.
    std::vector<Easing> Easings;
    CameraEffectStep Step;
};
