#pragma once

// Two linked openings in any two faces, and characters walked through them by a held stick.

#include "LinkCrossingHost.h"

#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MovementTuning.h>

#include <cmath>
#include <cstdint>
#include <vector>

namespace LinkCrossingTest
{
    inline constexpr float kStanding = 0.9f;
    inline constexpr float kHalfWidth = 1.0f;
    inline constexpr float kHalfHeight = 1.5f;
    inline constexpr float kDefaultRise = WorldLink{}.MinimumExitRise;
    inline constexpr float kHallX = 40.0f;

    inline const Quatf kOutOfAFloor = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(90.0f));
    inline const Quatf kOutOfACeiling = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f));
    inline const Quatf kOutOfAWall = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f));

    // A player's walk: quick to start and to stop on the ground, nothing slowing it in the air.
    struct Walk
    {
        float Stick = 1.0f;
        float GravityScale = 1.0f;
        // Where the stick is held, seen along the heading of the look.
        Vec3d Held = Vec3d::Forward();

        ResolvedMovementTuning Tuning(bool onGround) const
        {
            ResolvedMovementTuning tuning;
            tuning.MaxSpeed = 4.5f;
            tuning.Acceleration = 10.0f;
            tuning.Friction = onGround ? 6.0f : 0.0f;
            tuning.GravityScale = GravityScale;
            return tuning;
        }
    };

    struct MotionTrace
    {
        std::vector<Vec3d> Centres;
        std::vector<Vec3d> Velocities;

        friend bool operator==(const MotionTrace&, const MotionTrace&) = default;
    };

    // Two apertures of one size, the room's at the origin and the hall's at (kHallX, y, 0), and a floor under each.
    // `stands` turns all of it, and is the gravity frame of whoever walks it: places here are in their own axes.
    struct LinkedOpenings : LinkCrossingHost
    {
        LinkedOpenings(const Quatf& room, const Quatf& hall, float hallHeight, float rise,
                       const Quatf& stands = Quatf::Identity())
            : Frame{ stands }
        {
            AddBox(Vec3d(12.0f, 0.25f, 12.0f), Vec3d(0.0f, -0.25f, 0.0f));
            AddBox(Vec3d(12.0f, 0.25f, 12.0f), Vec3d(kHallX, -0.25f, 0.0f));
            const Vec2d mouth{ kHalfWidth, kHalfHeight };
            Import(kRoom, ApertureFacing(kRoomAperture, Vec3d::Zero(), FrameToWorld(Frame, room), mouth));
            Import(kHall, ApertureFacing(kHallAperture, FrameToWorld(Frame, Vec3d{ kHallX, hallHeight, 0.0f }),
                                         FrameToWorld(Frame, hall), mouth));
            WorldLink link = LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture);
            link.MinimumExitRise = rise;
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link));
            ImportLinks(links);
        }

        void AddBox(const Vec3d& halfExtents, const Vec3d& centre)
        {
            BodyDesc box;
            box.Shape = CollisionShape::MakeBox(halfExtents);
            box.Position = FrameToWorld(Frame, centre);
            box.Rotation = Frame.Rotation;
            box.Motion = BodyMotion::Static;
            box.Layer = CollisionLayer::Static;
            (void)Physics.AddBody(box);
        }

        // Where a walker stands `away` metres from the hall's wall and `along` it.
        static Vec3d AtTheWall(float away, float along) { return Vec3d{ kHallX - away, kStanding + 0.02f, along }; }

        // Looking along +X, at the hall's wall.
        EntityId Walker(const Vec3d& centre, const Vec3d& velocity = Vec3d::Zero())
        {
            World& world = Runtime.Entities();
            const EntityId walker = Character(FrameToWorld(Frame, centre), PersistentStoragePartition);
            EXPECT_TRUE(SetGravityAndTurnBody(world, walker, Frame.Rotation, { "test" }));
            world.AddComponent<LookOrientation>(walker, LookOrientation{ .Yaw = ToRadians(-90.0f) });
            world.TryGet<KinematicState>(walker)->Velocity = velocity;
            return walker;
        }

        const World& Reader() { return Runtime.Entities(); }
        bool Stands(EntityId walker) { return Reader().TryGet<SupportState>(walker)->Kind == SupportKind::Stable; }
        Vec3d VelocityOf(EntityId walker) { return Reader().TryGet<KinematicState>(walker)->Velocity; }
        std::uint32_t Crossings(EntityId walker) { return RelocationSerialOf(Reader(), walker); }

        // What a player holding the stick asks of the next tick.
        MovementIntent HoldStick(EntityId walker, const Walk& walk)
        {
            *Runtime.Entities().TryGet<ResolvedMovementTuning>(walker) = walk.Tuning(Stands(walker));
            const Quatf facing = Quatf::FromAxisAngle(Vec3d::Up(), LookOf(Reader(), walker).Yaw);
            return { .WishDir = facing.RotateVector(walk.Held) * walk.Stick };
        }

        void Step(EntityId walker, const Walk& walk)
        {
            const MovementIntent intent = HoldStick(walker, walk);
            *Runtime.Entities().TryGet<MovementIntent>(walker) = intent;
            Movers.Reconcile(Runtime.Entities(), Partitions);
            (void)Sets.BuildPending();
            StepCharacterTick(Runtime.Entities(), &Movers, walker, intent, TickIndex++, kDt);
            Traversal.Drain();
        }

        MotionTrace Record(EntityId walker, const Walk& walk, int ticks)
        {
            MotionTrace trace;
            for (int tick = 0; tick < ticks; ++tick)
            {
                Step(walker, walk);
                trace.Centres.push_back(Centre(walker));
                trace.Velocities.push_back(VelocityOf(walker));
            }
            return trace;
        }

        GravityFrame Frame;
        std::uint64_t TickIndex = 0;
    };

    // The hall's opening stands in a wall and the room's lies in its floor.
    struct WallToFloor : LinkedOpenings
    {
        explicit WallToFloor(float rise = kDefaultRise, const Quatf& stands = Quatf::Identity())
            : LinkedOpenings(kOutOfAFloor, kOutOfAWall, kHalfHeight, rise, stands)
        {
            AddBox(Vec3d(0.1f, 8.0f, 8.0f), Vec3d(kHallX + 0.1f, 4.0f, 0.0f));
        }

        EntityId WalkerAtTheWall(float away) { return Walker(AtTheWall(away, 0.1f)); }

        // The stick held until the walker stands in the room, has gone back through, or time is up.
        void WalkIn(EntityId walker, const Walk& walk)
        {
            const auto settled = [&] { return Crossings(walker) == 2 || (Crossings(walker) == 1 && Stands(walker)); };
            for (int tick = 0; tick < 400 && !settled(); ++tick)
                Step(walker, walk);
        }
    };

    // The hall's opening stands in a wall and the room's lies in its ceiling.
    struct WallToCeiling : LinkedOpenings
    {
        explicit WallToCeiling(float rise = kDefaultRise, const Quatf& stands = Quatf::Identity())
            : LinkedOpenings(kOutOfACeiling, kOutOfAWall, kHalfHeight, rise, stands)
        {
        }
    };
}
