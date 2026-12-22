#pragma once

#include <ecs/EntityId.h>

class EngineSchedule;
class Logger;
class PhysicsWorld;
class SystemOrder;
class World;
struct FrameUpdateContext;
struct LookOrientation;

//=============================================================================
// FirstPersonCameraSystem
//
// The player looks through the camera their body carries as a child, from
// inside it. The prefab places that child; the body's AimFacing turns it with
// the aim on the tick; this writes what the hierarchy cannot: the pitch, the
// eye's height while crouching, and the lean of a seat the body sits in. It
// also leaves the body itself out of the picture.
//
// Follows the local control subject. When it changes, the new body's camera
// child becomes the active camera; when there is none, nothing is active.
// Needs LocalLookFollowSystem registered beside it: the schedule stops at
// startup without it.
//=============================================================================
struct FirstPersonCameraSystem
{
    Logger* Log = nullptr;
    // What holds the fluid this eye is kept clear of; none in a game without physics.
    const PhysicsWorld* Physics = nullptr;

    static void Order(SystemOrder& order);
    void FrameUpdate(FrameUpdateContext& ctx);

private:
    void Attach(World& world, EntityId subject);
    [[nodiscard]] float DrawnPitch(const World& world, const LookOrientation& look,
                                   const FrameUpdateContext& ctx) const;
    void Place(World& world, float pitch, double alpha) const;

    // The body last attached to and the camera child it was attached through,
    // so attaching is an edge and pitch is written to a known entity.
    EntityId Body;
    EntityId Camera;
};

// Registers the camera, given the physics world when the game has one.
FirstPersonCameraSystem& RegisterFirstPersonCamera(EngineSchedule& schedule, Logger& log);
