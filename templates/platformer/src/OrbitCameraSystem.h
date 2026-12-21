#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/AimAngles.h>
#include <spatial/arm/SpringArm.h>

#include <cstdint>

class LocalCollisionSets;
class Logger;
class PhysicsWorld;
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

// The boom from `pivot` back to the camera, which looks along it the other way. A line of
// sight, so it passes either aperture of a link whichever way travellers may go.
[[nodiscard]] SpringArmReach OrbitBoom(const Vec3d& pivot, const AimAngles& aim, float distance);

//=============================================================================
// OrbitCameraSystem
//
// This game's camera policy: a camera of the game's own making orbits the body
// this machine drives, turned by the look action, at the end of a boom that
// walls shorten. The
// body does not aim -- it faces where it runs -- so nothing here reads a
// LookOrientation; the look action turns the camera and only the camera.
//=============================================================================
struct OrbitCameraSystem
{
    Logger* Log = nullptr;
    // What the boom stops at, and the fluid the camera stays out of until the body is under.
    const PhysicsWorld* Physics = nullptr;
    const LocalCollisionSets* LocalCollision = nullptr;

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    EntityId Body;
    EntityId Camera;
    SpringArm Boom;
};
