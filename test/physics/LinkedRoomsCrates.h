#pragma once

// Crates in a room and a hall joined by one link, stepped as the engine steps them.

#include "LinkedRooms.h"

#include <algorithm>
#include <string_view>

namespace LinkCrossingTest
{
inline constexpr Vec3d kCrateHalf(0.2f, 0.2f, 0.2f);
inline constexpr float kNear[] = { 0.0f, 4000.0f };

inline const far_places::Facing& FacingNamed(std::string_view name)
{
    return *std::ranges::find_if(far_places::Facings(), [&](const far_places::Facing& facing) { return facing.Name == name; });
}

struct Crates : LinkedRooms
{
    explicit Crates(const far_places::Facing& facing, const Vec3d& place = Vec3d::Zero(),
                    std::uint32_t directions = DockDirectionBoth, LinkGravity gravity = LinkGravity::Preserved)
        : LinkedRooms(facing, place, far_places::HallDoorBeside(place), directions, gravity)
    {
    }

    // At `local` in the room's own axes, moving at `velocity` in them.
    EntityId Crate(const Vec3d& local, const Vec3d& velocity, float gravityScale = 0.0f,
                   const Vec3d& half = kCrateHalf)
    {
        RigidBody body;
        body.Motion = BodyMotion::Dynamic;
        body.Mass = 10.0f;
        body.GravityScale = gravityScale;
        body.LinearDamping = 0.0f;
        body.AngularDamping = 0.0f;
        body.LinearVelocity = Faces.RoomRotation.RotateVector(velocity);
        return Body(CollisionShape::MakeBox(half), { InTheRoom(local), Faces.RoomRotation, Vec3d::One() }, body, kRoom);
    }

    void Step(int ticks)
    {
        for (int tick = 0; tick < ticks; ++tick)
            StepBodies();
    }

    // Under each door, to who stands in front of it as it hangs on a wall.
    void AddFloors()
    {
        const Vec3d centre(0.0f, -1.25f, -2.0f);
        const Vec3d floorHalf(3.0f, 0.25f, 2.0f);
        AddSolidBox(InTheRoom(centre), floorHalf, Faces.RoomRotation);
        AddSolidBox(InTheHall(centre), floorHalf, Faces.HallRotation);
    }

    // From the hall's door in its own axes.
    Vec3d SeenFromTheHallDoor(const Vec3d& place) const
    {
        return Faces.HallRotation.Conjugate().RotateVector(place - HallDoor);
    }
    GravityFrame FrameOfBody(EntityId crate) { return GravityFrameOf(Runtime.Entities(), crate); }
    Vec3d UpOfBody(EntityId crate) { return Physics.GetUp(BodyOf(crate)); }

    float InFrontOfTheRoomDoor(EntityId crate) { return ApertureSignedDistance(Door().FrameA, Centre(crate)); }
    float InFrontOfTheHallDoor(EntityId crate) { return ApertureSignedDistance(Door().FrameB, Centre(crate)); }
};
}
