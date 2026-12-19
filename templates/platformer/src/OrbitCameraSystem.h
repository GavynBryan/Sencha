#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/AimAngles.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/ResolvedLinks.h>

#include <cstdint>
#include <span>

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

// The camera's pose for a boom from `pivot`, continued through the first linked
// aperture it enters: on the far side, looking back through it.
[[nodiscard]] Transform3f OrbitCameraPose(const Vec3d& pivot, const AimAngles& aim, float distance,
                                          std::span<const ResolvedLink> links);

//=============================================================================
// OrbitCameraSystem
//
// This game's camera policy: a camera of the game's own making orbits the body
// this machine drives, turned by the look action, at a fixed boom length. The
// body does not aim -- it faces where it runs -- so nothing here reads a
// LookOrientation; the look action turns the camera and only the camera.
//=============================================================================
struct OrbitCameraSystem
{
    Logger* Log = nullptr;
    // What holds the fluid the camera stays out of until the body is under; none in a game without physics.
    const PhysicsWorld* Physics = nullptr;

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    EntityId Body;
    EntityId Camera;
};
