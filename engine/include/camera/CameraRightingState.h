#pragma once

#include <camera/CameraEffectTiming.h>
#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/transform/PoseLean.h>

#include <cstdint>
#include <optional>

class Logger;
class World;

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
// crosses: docs/gameplay/camera.md, "Righting". `duration` is the seconds that takes; zero rights it
// at once.
class ViewRighting
{
public:
    // A camera that hangs from its rig: the top of its chain of parents, with the view where it is drawn.
    void UpdateHanging(const World& world, EntityId camera, float duration, const CameraEffectClock& now);
    // A camera whose own system places it, from where that system puts the view.
    void Update(const World& world, const PlacedView& view, float duration, const CameraEffectClock& now);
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

    // Crossings the view stood upright at for want of room (LeanFollower::kMostCrossings), since the start.
    [[nodiscard]] std::uint64_t Refused() const { return RefusedInAll; }

private:
    struct PlaceOnRig
    {
        Transform3f ViewInRig = Transform3f::Identity();
        Quatf RigRotation = Quatf::Identity();
    };

    [[nodiscard]] bool Followable(const World& world, EntityId camera, float duration) const;
    void Follow(const World& world, const PlacedView& view, float duration, const CameraEffectClock& now);
    void StartOver(const World& world, const PlacedView& view, const PlaceOnRig& place);
    void QueueCrossings(const World& world, const PlacedView& view, const PlaceOnRig& place, float duration,
                        const CameraEffectClock& now);
    void DropAndFollowFrom(std::uint32_t serial);
    void RememberPlaceOncePastCrossings(const PlaceOnRig& place, std::uint32_t drawnSerial);

    LeanFollower Follower;
    EasedLean Presented;
    EntityId Camera;
    EntityId Rig;
    // The rig's serial up to which its crossings are followed.
    std::uint32_t FollowedSerial = 0;
    // Held while the rig is drawn before a followed crossing, so it stays what was drawn.
    PlaceOnRig LastPlace;
    CameraEffectStep Step;
    std::uint64_t RefusedInAll = 0;
};

// A World resource, local to this machine and never replicated: the righting of the active
// camera when it hangs from what crosses, and the player's setting for every view righted.
class CameraRightingState
{
public:
    CameraRightingSettings Settings;

    void Update(const World& world, EntityId camera, const CameraEffectClock& now);
    [[nodiscard]] PoseLean LeanFor(EntityId camera) const { return ActiveHangingCamera.LeanFor(camera); }

    // Once a frame; logs each end of a run of frames with crossings past the limit.
    void ReportRefusals(Logger& log);

private:
    ViewRighting ActiveHangingCamera;
    std::uint64_t RefusedWhenReported = 0;
    RepeatedFailureLog Overload;
};
