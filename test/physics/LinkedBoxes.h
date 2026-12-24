#pragma once

// Boxes in two rooms joined by one link, seen as the hall sees them.

#include "LinkedRooms.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace LinkCrossingTest
{
    inline constexpr float kTurns[] = { 0.0f, 90.0f, 180.0f };

    // Two doors in two walls, the second turned about up.
    inline far_places::Facing WallsTurned(float degrees)
    {
        return { "walls", far_places::TurnedDegrees(0.0f, 0.0f), far_places::TurnedDegrees(degrees, 0.0f) };
    }

    // Two openings that differ by how far one is tipped over: a wall, a floor, a wall upside down.
    inline far_places::Facing WallTipped(float degrees)
    {
        return { "tipped", far_places::TurnedDegrees(0.0f, 0.0f), far_places::TurnedDegrees(0.0f, degrees) };
    }

    // A floor that opens into a ceiling, turned about up, so that weight points one way on both sides.
    inline far_places::Facing FloorOverCeiling(float degrees)
    {
        return { "floor over ceiling", far_places::TurnedDegrees(0.0f, 90.0f),
                 far_places::TurnedDegrees(degrees, -90.0f) };
    }

    enum class In : std::uint8_t
    {
        Room,
        Hall,
    };

    struct Box
    {
        In Side = In::Room;
        // In the door's own axes: right, up and back behind its plane.
        Vec3d At = Vec3d::Zero();
        Vec3d Velocity = Vec3d::Zero();
        Vec3d Half{ 0.25f, 0.25f, 0.25f };
        float Mass = 10.0f;
        float Friction = kDefaultBodyFriction;
        float Bounce = 0.0f;
        float GravityScale = 0.0f;
        GameplayTagId SurfaceKind{};
    };

    struct LinkedBoxes : LinkedRooms
    {
        explicit LinkedBoxes(const far_places::Facing& facing)
            : LinkedRooms(facing, Vec3d::Zero(), far_places::HallDoorBeside(Vec3d::Zero()))
        {
        }

        const Quatf& Turned(In side) const { return side == In::Room ? Faces.RoomRotation : Faces.HallRotation; }
        Vec3d Inside(In side, const Vec3d& local) const
        {
            return side == In::Room ? InTheRoom(local) : InTheHall(local);
        }

        EntityId Add(const Box& box)
        {
            RigidBody body;
            body.Motion = BodyMotion::Dynamic;
            body.Mass = box.Mass;
            body.GravityScale = box.GravityScale;
            body.LinearDamping = 0.0f;
            body.AngularDamping = 0.0f;
            body.LinearVelocity = Turned(box.Side).RotateVector(box.Velocity);
            const Transform3f pose{ Inside(box.Side, box.At), Turned(box.Side), Vec3d::One() };
            const EntityId entity =
                Body(CollisionShape::MakeBox(box.Half), pose, body, box.Side == In::Room ? kRoom : kHall);
            Collider& collider = *Runtime.Entities().TryGet<Collider>(entity);
            collider.Friction = box.Friction;
            collider.Restitution = box.Bounce;
            collider.SurfaceKind = box.SurfaceKind;
            return entity;
        }

        // A platform in the hall that only its own velocity moves, by the plane of the hall's door.
        PhysicsBodyId AddPlatform(const Vec3d& at, const Vec3d& half)
        {
            BodyDesc platform;
            platform.Shape = CollisionShape::MakeBox(half);
            platform.Position = InTheHall(at);
            platform.Rotation = Faces.HallRotation;
            platform.Motion = BodyMotion::Kinematic;
            platform.Layer = CollisionLayer::Moving;
            return Physics.AddBody(platform);
        }

        void Step(int ticks = 1)
        {
            for (int tick = 0; tick < ticks; ++tick)
            {
                StepBodies();
                MostContacts = std::max(MostContacts, Physics.LinkContactCount());
                for (const ContactEvent& event : Physics.ContactEvents())
                    Events.push_back(event);
            }
        }

        bool IsInTheRoom(EntityId box) { return Runtime.Entities().GetEntityPartition(box) == PartitionOf(kRoom); }
        // Everything as the hall sees it, with what is in the room where it would come out.
        BodyTransform PoseInTheHall(EntityId box)
        {
            const BodyTransform pose = Physics.GetBodyTransform(BodyOf(box));
            const Transform3f& through = Door().AToB;
            return IsInTheRoom(box)
                ? BodyTransform{ through.TransformPoint(pose.Position), through.Rotation * pose.Rotation }
                : pose;
        }
        Vec3d TurnedToTheHall(EntityId box, const Vec3d& direction)
        {
            return IsInTheRoom(box) ? Door().AToB.Rotation.RotateVector(direction) : direction;
        }
        Vec3d VelocityInTheHall(EntityId box) { return TurnedToTheHall(box, VelocityOf(box)); }
        Vec3d SpinInTheHall(EntityId box) { return TurnedToTheHall(box, Physics.GetAngularVelocity(BodyOf(box))); }
        // Metres in front of the hall's door.
        float Out(EntityId box) { return ApertureSignedDistance(Door().FrameB, PoseInTheHall(box).Position); }

        std::uint32_t MostContacts = 0;
        std::vector<ContactEvent> Events;
    };
}
