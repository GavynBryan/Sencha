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

// How much of a lean has eased off after `elapsed` of `seconds`: none at the crossing, all of it
// at the end, on a smoothstep.
[[nodiscard]] float ShareEasedOff(double elapsed, double seconds);

// What is left of `lean` after `elapsed` of `seconds`: the turn by the shortest way and the
// offset in a straight line, both by ShareEasedOff.
[[nodiscard]] ViewLean EaseLean(const ViewLean& lean, double elapsed, double seconds);

// `pose` moved and turned by `lean`.
[[nodiscard]] Transform3f LeanedPose(const Transform3f& pose, const ViewLean& lean);

// A camera's view as the system that places it puts it, before any lean.
struct PlacedView
{
    EntityId Camera;
    // The entity whose link crossings carry the view: the crossings that are followed.
    EntityId Rig;
    // In world space, where the camera's own system places the view.
    Transform3f Pose = Transform3f::Identity();
    // The rig's RelocationSerial the pose is drawn after.
    std::uint32_t Serial = 0;
    // For a system that draws the lean its own way: the turn off its placed view it drew last frame,
    // which a crossing then carries instead of the lean as EaseLean would draw it.
    std::optional<Quatf> TurnDrawnLastFrame = std::nullopt;
};

// A view easing from where a link that tilts world up carried it to upright, as its rig
// crosses: docs/gameplay/camera.md, "Righting". `seconds` is how long that takes; zero rights it
// at once.
class ViewRighting
{
public:
    // A camera that hangs from its rig: the top of its chain of parents, with the view where it is drawn.
    void UpdateHanging(const World& world, EntityId camera, float seconds, const CameraEffectClock& now);
    // A camera whose own system places it, from where that system puts the view.
    void Update(const World& world, const PlacedView& view, float seconds, const CameraEffectClock& now);
    void Clear();

    // This frame's lean for `camera`; settled for any other camera.
    [[nodiscard]] ViewLean LeanFor(EntityId camera) const;

    // The lean at the crossing that this frame's lean for `camera` is eased from, and the share of it left.
    struct LeanBeingEased
    {
        ViewLean AtCrossing;
        float Left = 0.0f;
    };
    [[nodiscard]] LeanBeingEased EasingFor(EntityId camera) const;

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
    // Whether `camera` is followed this update; if it is not, nothing of it is kept.
    [[nodiscard]] bool BeginUpdate(const World& world, EntityId camera, float seconds);
    void Follow(const World& world, const PlacedView& view, const CameraEffectClock& now);
    void RestartUnlessContinued(const World& world, const PlacedView& view, const CameraEffectClock& now);
    void FollowCrossings(const World& world, const PlacedView& view, const CameraEffectClock& now);
    [[nodiscard]] bool CanReadCrossing(const World& world, std::uint32_t serial, std::uint32_t drawnSerial) const;
    [[nodiscard]] std::optional<TimedCrossing> CrossingThatReached(const World& world, std::uint32_t serial,
                                                                   const CameraEffectClock& now) const;
    void QueueCrossing(const TimedCrossing& crossed, std::uint32_t serial, const std::optional<Quatf>& turnDrawn);
    void ShowLatestDrawnEasing(std::uint32_t drawnSerial, const Quatf& viewRotationInRig);
    void RememberPlaceOnRig(const Transform3f& rig, const Transform3f& viewInRig);
    [[nodiscard]] ViewLean LeanDrawnAt(const World& world, const CameraEffectClock& now);
    void ForgetEasings(std::uint32_t followedSerial);

    ViewLean Presented;
    float PresentedShareLeft = 0.0f;
    EntityId Camera;
    EntityId Rig;
    // How long the update in progress takes to right a view.
    float Seconds = 0.0f;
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

// A World resource, local to this machine and never replicated: the righting of the active
// camera when it hangs from what crosses, and the player's setting for every view righted.
class CameraRightingState
{
public:
    CameraRightingSettings Settings;

    void Update(const World& world, EntityId camera, const CameraEffectClock& now);
    [[nodiscard]] ViewLean LeanFor(EntityId camera) const { return ActiveHangingCamera.LeanFor(camera); }

private:
    ViewRighting ActiveHangingCamera;
};
