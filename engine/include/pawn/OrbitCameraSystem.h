#pragma once

#include <camera/CameraRightingState.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/ResolvedLinks.h>

#include <cstdint>
#include <span>

class EngineSchedule;
class Logger;
class PhysicsWorld;
class SystemOrder;
class World;
struct FrameUpdateContext;

// How far down the orbit looks until the player turns it.
inline constexpr float kOrbitRestPitch = -0.45f;

// Where the orbit is looking from. Written by the look action each frame, read
// by the steering system for its frame: the two agree because they read one
// resource rather than each deriving a yaw of their own.
struct OrbitCameraState
{
    float Yaw = 0.0f;
    float Pitch = kOrbitRestPitch;
    float Distance = 6.0f;
    float MinPitch = -1.2f;
    float MaxPitch = 0.2f;
    // Above the body's origin, so the boom pivots around its chest and not its feet.
    float PivotHeight = 1.0f;

    // The body whose relocations the orbit follows, the RelocationSerial whose frame
    // Yaw and Pitch are in, and what its last change of serial added to them.
    EntityId Followed;
    std::uint32_t FollowedSerial = 0;
    AimAngles LastTurn;
};

// Turns the orbit by each relocation `body` made since it last looked, so held
// input keeps pushing the way it pushed.
void FollowRelocations(OrbitCameraState& orbit, const World& world, EntityId body);

// Where the orbit looks in the frame of the serial the body is drawn after: one
// relocation behind while the body is still drawn from before its latest jump.
[[nodiscard]] AimAngles DrawnOrbitAim(const OrbitCameraState& orbit, std::uint32_t drawnSerial);

// The boom `aim` points from `pivot`: placed at the pivot, looking along the aim.
[[nodiscard]] Transform3f OrbitBoom(const Vec3d& pivot, const AimAngles& aim);

// What a lean at a crossing does to the orbit's angles: the boom it carried, pitched within the
// limits, less the upright aim, the yaw the shorter way round.
struct BoomLean
{
    AimAngles Aim;
    float Roll = 0.0f;
};

[[nodiscard]] BoomLean BoomLeanOf(const AimAngles& upright, const Quatf& turnAtCrossing, const PitchLimits& limits);

// The boom from `pivot` at the `upright` aim with `left` of `lean` still on it, pitched within `limits`.
[[nodiscard]] Transform3f LeanedBoom(const Vec3d& pivot, const AimAngles& upright, const BoomLean& lean, float left,
                                     const PitchLimits& limits);

// The orbit's righting: its view, the lean being eased read once in the orbit's angles (so a boom near
// straight up or down never swaps yaw and roll between frames), and the turn it last drew. A read is
// keyed by the turn alone, which is safe: a turn that does not depend on the aim is the identity.
struct OrbitRighting
{
    ViewRighting View;
    Quatf TurnRead = Quatf::Identity();
    BoomLean Read;
    // Off the upright boom, which a crossing carries in place of the lean the follower eases.
    Quatf TurnDrawn = Quatf::Identity();
};

// The camera `distance` behind `boom`, continued through the first linked aperture that the line
// of sight from `sightStart` to it enters: on the far side, looking back through it. A leaned
// boom starts from its upright pivot, as the carried one may still be behind the exit's plane.
[[nodiscard]] Transform3f BoomCameraPose(const Transform3f& boom, float distance, std::span<const ResolvedLink> links,
                                         const Vec3d& sightStart);

struct OrbitPlacement
{
    Transform3f Camera;
    Vec3d UprightPivot;
};

// Where the orbit holds `camera` behind `body` as it is drawn `now`. After a crossing that tilts
// world up, `righting` eases the boom from where the link carried it to upright.
[[nodiscard]] OrbitPlacement PlaceOrbitCamera(const World& world, const OrbitCameraState& orbit,
                                              OrbitRighting& righting, EntityId body, EntityId camera,
                                              const CameraEffectClock& now);

//=============================================================================
// OrbitCameraSystem
//
// A third-person camera: a camera of the kit's own making orbits the body this
// machine drives, turned by the look action (LookInputBinding), at a fixed boom
// length. The body does not aim -- it faces where it runs -- so nothing here
// reads a LookOrientation; the look action turns the camera and only the camera.
// OrbitSteeringSystem steers in its frame.
//=============================================================================
struct OrbitCameraSystem
{
    Logger* Log = nullptr;
    // What holds the fluid the camera stays out of until the body is under; none in a game without physics.
    const PhysicsWorld* Physics = nullptr;

    static void Order(SystemOrder& order);
    void FrameUpdate(FrameUpdateContext& ctx);

private:
    static void TurnOrbit(const World& world, OrbitCameraState& orbit);
    void Follow(World& world, EntityId subject);

    EntityId Body;
    EntityId Camera;
    OrbitRighting Righting;
};

// Registers the camera, given the physics world when the game has one.
OrbitCameraSystem& RegisterOrbitCamera(EngineSchedule& schedule, Logger& log);
