#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/ResolvedLinks.h>

#include <cstdint>
#include <span>

class Logger;
class World;
struct FrameUpdateContext;

// Where the orbit is looking from. Written by the look action each frame, read
// by the steering system for its frame: the two agree because they read one
// resource rather than each deriving a yaw of their own.
struct OrbitCameraState
{
    float Yaw = 0.0f;
    float Pitch = -0.45f;
    float Distance = 6.0f;
    float MinPitch = -1.2f;
    float MaxPitch = 0.2f;
    // Above the body's origin, so the boom pivots around its chest and not its feet.
    float PivotHeight = 1.0f;

    // The body whose relocations Yaw follows, the RelocationSerial whose frame
    // Yaw is in, and the turn its last change of serial took.
    EntityId Followed;
    std::uint32_t FollowedSerial = 0;
    float LastTurn = 0.0f;
};

// Turns the orbit by each relocation `body` made since it last looked, so held
// input keeps pushing the way it pushed. The turn comes from the body's
// RelocationTurns when it carries them, else from the frame's FrameRelocations.
void FollowRelocations(OrbitCameraState& orbit, const World& world, EntityId body);

// The orbit's yaw in the frame of the serial the body is drawn after: one
// relocation behind while the body is still drawn from before its latest jump.
[[nodiscard]] float DrawnOrbitYaw(const OrbitCameraState& orbit, std::uint32_t drawnSerial);

// Where a camera orbiting `pivot` stands and how it faces: the boom from the
// pivot back to the camera, continued through the first linked aperture it
// enters, so a boom reaching back through an aperture puts the camera on the far
// side looking through it.
[[nodiscard]] Transform3f OrbitCameraPose(const Vec3d& pivot, float yaw, float pitch, float distance,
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

    void FrameUpdate(FrameUpdateContext& ctx);

private:
    EntityId Body;
    EntityId Camera;
};
