#pragma once

#include <camera/CameraRightingState.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/Transform3d.h>
#include <spatial/arm/SpringArm.h>
#include <world/GravityFrame.h>

#include <cstdint>

class EngineSchedule;
class LocalCollisionSets;
class Logger;
class PhysicsWorld;
class SystemOrder;
class World;
struct FrameUpdateContext;

// How far down the orbit looks until the player turns it.
inline constexpr float kOrbitRestPitch = -0.45f;

// Where the orbit is looking from. Written by the look action each frame, read
// by the steering system for its frame: the two agree because they read one
// resource rather than each deriving a yaw of their own. Its angles and its pivot's
// height are measured in the body's gravity frame (world/GravityFrame.h).
struct OrbitCameraState
{
    float Yaw = 0.0f;
    float Pitch = kOrbitRestPitch;
    float Distance = 6.0f;
    float MinPitch = -1.2f;
    float MaxPitch = 0.2f;
    // Above the body's origin along its own up, so the boom pivots around its chest and not its feet.
    float PivotHeight = 1.0f;

    // The body whose relocations the orbit follows, the RelocationSerial whose frame
    // Yaw and Pitch are in, and what its last change of serial added to them.
    EntityId Followed;
    std::uint32_t FollowedSerial = 0;
    AimAngles LastTurn;
    // The body's gravity frame at the last look, and at the look before its last change of serial.
    GravityFrame FrameLastFollowed;
    GravityFrame FrameBeforeLastRelocation;
};

// Turns the orbit by each relocation `body` made since it last looked, so held
// input keeps pushing the way it pushed.
void FollowRelocations(OrbitCameraState& orbit, const World& world, EntityId body);

// Where the orbit looks in the frame of the serial the body is drawn after: one
// relocation behind while the body is still drawn from before its latest jump.
[[nodiscard]] AimAngles DrawnOrbitAim(const OrbitCameraState& orbit, std::uint32_t drawnSerial);

// The gravity frame those angles are measured in: the body's as it was, while it is drawn from before a link that took
// its gravity along.
[[nodiscard]] GravityFrame DrawnOrbitFrame(const OrbitCameraState& orbit, const World& world, EntityId body,
                                           std::uint32_t drawnSerial);

// The boom `aim` points from `pivot`, in the world: placed at the pivot, looking along the aim, which is measured in
// the body's gravity `frame`.
[[nodiscard]] Transform3f OrbitBoom(const GravityFrame& frame, const Vec3d& pivot, const AimAngles& aim);

// What a lean at a crossing does to the orbit's angles: the boom it carried, pitched within the
// limits, less the upright aim, the yaw the shorter way round.
struct BoomLean
{
    AimAngles Aim;
    float Roll = 0.0f;
};

[[nodiscard]] BoomLean BoomLeanOf(const AimAngles& upright, const Quatf& turnAtCrossing, const PitchLimits& limits);

// OrbitBoom at the `upright` aim with `left` of `lean` still on it, pitched within `limits`.
[[nodiscard]] Transform3f LeanedBoom(const GravityFrame& frame, const Vec3d& pivot, const AimAngles& upright,
                                     const BoomLean& lean, float left, const PitchLimits& limits);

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

// What `boom` asks of the arm that holds the camera `distance` behind it, reached from `sightStart`. A leaned boom is
// reached from its upright pivot, as the carried one may still be behind the exit's plane. A line of sight, so it
// passes either aperture of a link whichever way travellers may go.
[[nodiscard]] SpringArmReach BoomReach(const Transform3f& boom, float distance, const Vec3d& sightStart);

// How the orbit reaches back to `camera` from the upright pivot over `body` as it is drawn `now`. After a crossing that
// tilts the body, `righting` eases the boom from where the link carried it to upright.
[[nodiscard]] SpringArmReach OrbitReach(const World& world, const OrbitCameraState& orbit, OrbitRighting& righting,
                                        EntityId body, EntityId camera, const PresentationClock& now);

//=============================================================================
// OrbitCameraSystem
//
// A third-person camera: a camera of the kit's own making orbits the body this
// machine drives, turned by the look action (LookInputBinding), at the end of a
// boom that walls shorten. The body does not aim -- it faces where it runs -- so
// nothing here reads a LookOrientation; the look action turns the camera and only
// the camera. OrbitSteeringSystem steers in its frame.
//=============================================================================
struct OrbitCameraSystem
{
    Logger* Log = nullptr;
    // What the boom stops at, and the fluid the camera stays out of until the body is under. Null, there is
    // no camera.
    const PhysicsWorld* Physics = nullptr;
    const LocalCollisionSets* LocalCollision = nullptr;

    static void Order(SystemOrder& order);
    void FrameUpdate(FrameUpdateContext& ctx);

private:
    static void TurnOrbit(const World& world, OrbitCameraState& orbit);
    void Follow(World& world, EntityId subject);

    EntityId Body;
    EntityId Camera;
    OrbitRighting Righting;
    SpringArm Arm;
};

// Registers the camera, given the physics world when the game has one.
OrbitCameraSystem& RegisterOrbitCamera(EngineSchedule& schedule, Logger& log);
