#pragma once

#include <camera/CameraEffectTiming.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/transform/PoseLean.h>

#include <cstdint>
#include <optional>

class World;
struct PresentationSample;

struct CameraRightingSettings
{
    // How long a view takes to come upright; zero rights it at once.
    float Seconds = 0.3f;
};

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
    [[nodiscard]] PoseLean LeanFor(EntityId camera) const;

    // The lean at the crossing that this frame's lean for `camera` is eased from, and the share of it left.
    struct LeanBeingEased
    {
        PoseLean AtCrossing;
        float Left = 0.0f;
    };
    [[nodiscard]] LeanBeingEased EasingFor(EntityId camera) const;

private:
    [[nodiscard]] bool Followable(const World& world, EntityId camera) const;
    // Whether `camera` is followed this update; if it is not, nothing of it is kept.
    [[nodiscard]] bool BeginUpdate(const World& world, EntityId camera, float seconds);
    void Follow(const World& world, const PlacedView& view, const CameraEffectClock& now);
    void RestartUnlessContinued(const World& world, const PlacedView& view, const CameraEffectClock& now);
    void FollowCrossings(const World& world, const PlacedView& view, const CameraEffectClock& now);
    [[nodiscard]] bool CanReadCrossing(const World& world, std::uint32_t serial, std::uint32_t drawnSerial) const;
    [[nodiscard]] std::optional<TimedCrossing> CrossingThatReached(const World& world, std::uint32_t serial,
                                                                   const CameraEffectClock& now) const;
    void RememberPlaceOnRig(const Transform3f& rig, const Transform3f& viewInRig);
    [[nodiscard]] PoseLean LeanDrawnAt(const World& world, const CameraEffectClock& now);
    void SettleAt(std::uint32_t serial);

    LeanFollower Lean;
    PoseLean Presented;
    EntityId Camera;
    EntityId Rig;
    // How long the update in progress takes to right a view.
    float Seconds = 0.0f;
    // The rig's serial up to which its crossings are followed.
    std::uint32_t FollowedSerial = 0;
    // Held while the rig is drawn before a followed crossing, so they stay what they were drawn as.
    Transform3f ViewInRigLastFrame = Transform3f::Identity();
    Quatf RigRotationLastFrame = Quatf::Identity();
    CameraEffectStep Step;
};

// A World resource, local to this machine and never replicated: the righting of the active
// camera when it hangs from what crosses, and the player's setting for every view righted.
class CameraRightingState
{
public:
    CameraRightingSettings Settings;

    void Update(const World& world, EntityId camera, const CameraEffectClock& now);
    [[nodiscard]] PoseLean LeanFor(EntityId camera) const { return ActiveHangingCamera.LeanFor(camera); }

private:
    ViewRighting ActiveHangingCamera;
};
