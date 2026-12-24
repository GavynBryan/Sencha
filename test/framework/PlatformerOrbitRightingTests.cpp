// The platformer's orbit camera through a link that tilts world up: the boom keeps the picture
// the link carried it to, within the orbit's pitch limits, and eases upright
// (docs/gameplay/camera.md, "Righting").

#include <gtest/gtest.h>

#include "../support/LinkedZonesFixture.h"
#include "../support/TurnedUps.h"
#include <pawn/OrbitCameraSystem.h>

#include <app/GameContexts.h>
#include <camera/CameraRightingState.h>
#include <core/logging/LoggingProvider.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <input/InputFrame.h>
#include <participant/LocalControl.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/PresentationLeans.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <cmath>
#include <iterator>
#include <numbers>
#include <ostream>
#include <string_view>
#include <vector>

using namespace linked_zones;

namespace
{
    constexpr ZoneId kRoom{ 0x91 };
    constexpr ZoneId kHall{ 0x92 };
    constexpr PersistentEntityId kEntryAperture{ 0x10 };
    constexpr PersistentEntityId kExitAperture{ 0x20 };
    constexpr LinkId kDoor{ 0xd2 };
    constexpr float kDt = 1.0f / 60.0f;
    constexpr int kFramesPerTick = 4;
    constexpr float kRightingSeconds = CameraRightingSettings{}.Seconds;
    constexpr float kHalfTurn = std::numbers::pi_v<float>;
    // The ease turns a boom at its steepest 1.5 times as fast as a steady turn through the same angle.
    constexpr float kSteepestEase = 1.5f;
    const PitchLimits kOrbitLimits{ OrbitCameraState{}.MinPitch, OrbitCameraState{}.MaxPitch };
    constexpr float kRoundingMargin = 1.0e-3f;
    // Within this share of the righting time the picture still stands visibly off the upright one.
    constexpr float kEarlyInTheEase = 0.5f;
    constexpr float kVisiblyLeaning = 0.05f;
    // How near a pitch limit a carried picture has to be for the first frame to be pitched back from it.
    constexpr float kClearOfPitchLimit = 0.05f;
    constexpr float kMetresOfCarrying = 0.02f;
    constexpr float kRadiansOfCarrying = 3.0e-3f;

    Transform3f ApertureAt(const Vec3d& position, float pitchDegrees, float yawDegrees, float rollDegrees = 0.0f)
    {
        return Transform3f{ position, Quatf::FromPitchYawRollDegrees({ pitchDegrees, yawDegrees, rollDegrees }),
                            Vec3d::One() };
    }

    struct Passage
    {
        const char* Name = "";
        Transform3f Entry;
        Transform3f Exit;
        float Speed = 5.0f;
        LinkGravity Gravity = LinkGravity::Preserved;
    };

    std::ostream& operator<<(std::ostream& out, const Passage& passage) { return out << passage.Name; }

    constexpr Vec3d kEntryAt{ 0.0f, 1.0f, 0.0f };
    constexpr Vec3d kExitAt{ 40.0f, 5.0f, 0.0f };
    // The two ends are apart along x, so which side of the link a camera is on reads from where it is.
    constexpr float kBetweenTheEnds = (kEntryAt.X + kExitAt.X) / 2.0f;

    Passage FloorToWall()
    {
        return { "floor to wall", ApertureAt(kEntryAt, 90, 0), ApertureAt(kExitAt, 0, 90), 14.0f };
    }
    Passage FloorToFloor()
    {
        return { "floor to floor", ApertureAt(kEntryAt, 90, 0), ApertureAt(kExitAt, 90, 50), 9.0f };
    }

    Passage WallToFloor() { return { "wall to floor", ApertureAt(kEntryAt, 0, 0), ApertureAt(kExitAt, 90, 30) }; }

    std::vector<Passage> Tilted()
    {
        return { FloorToWall(),
                 FloorToFloor(),
                 WallToFloor(),
                 { "wall to ceiling", ApertureAt(kEntryAt, 0, 0), ApertureAt(kExitAt, -90, 0) },
                 { "slope to wall", ApertureAt(kEntryAt, 40, 20), ApertureAt(kExitAt, 0, 90), 6.0f },
                 { "wall to rolled wall", ApertureAt(kEntryAt, 0, 0), ApertureAt(kExitAt, 0, 90, 70) } };
    }

    const AimAngles kAims[] = { { 0.0f, -0.45f }, { 2.0f, -0.1f }, { -1.1f, -0.9f }, { 3.0f, 0.2f },
                                { 0.7f, -1.2f },  { -2.2f, -0.45f }, { -0.6f, 0.1f }, { 1.6f, 0.2f } };

    float Pitch(const Transform3f& camera) { return std::asin(camera.Rotation.RotateVector(Vec3d::Forward()).Y); }

    // How far the picture turns about where it looks, off the level picture looking the same way.
    float Roll(const Transform3f& camera)
    {
        const Vec3d looking = camera.Rotation.RotateVector(Vec3d::Forward());
        const Vec3d levelRight = looking.Cross(Vec3d::Up()).Normalized();
        const Vec3d right = camera.Rotation.RotateVector(Vec3d::Right());
        return std::atan2(right.Dot(levelRight.Cross(looking)), right.Dot(levelRight));
    }

    float AngleBetween(const Quatf& a, const Quatf& b)
    {
        const Quatf between = a.Conjugate() * b;
        return 2.0f * std::atan2(Vec3d(between.X, between.Y, between.Z).Magnitude(), std::abs(between.W));
    }

    // `passage` with both its ends turned by `turn`, as a level built under another up would have it.
    Passage Turned(Passage passage, const Quatf& turn)
    {
        const Transform3f about{ Vec3d::Zero(), turn, Vec3d::One() };
        passage.Entry = about * passage.Entry;
        passage.Exit = about * passage.Exit;
        return passage;
    }

    // A platformer body going straight through a link at a steady speed, its orbit camera placed every frame.
    struct OrbitTraveller
    {
        // `stands` is its gravity frame, which the orbit's aim is measured in.
        OrbitTraveller(const Passage& passage, const AimAngles& aim, const Quatf& stands = Quatf::Identity())
        {
            constexpr Vec2d kHalfExtents{ 1.0f, 1.5f };
            Zones.Import(kRoom, ZoneWith({ { kEntryAperture, passage.Entry, kHalfExtents } }));
            Zones.Import(kHall, ZoneWith({ { kExitAperture, passage.Exit, kHalfExtents } }));
            WorldLink link = Link(kDoor, kRoom, kEntryAperture, kHall, kExitAperture);
            link.Gravity = passage.Gravity;
            Zones.Author({ link });
            Zones.Resolve();
            World& world = Entities();
            InstallMovementVocabulary(world);

            const ApertureFrame& entry = Door().FrameA;
            const Transform3f pose{ entry.Origin + entry.Normal * 0.31f, StandingRotation(GravityFrame{ stands }, 0.0f),
                                    Vec3d::One() };
            Body = world.CreateEntity();
            world.AddComponent(Body, LocalTransform{ pose });
            world.AddComponent(Body, WorldTransform{ pose });
            world.AddComponent(Body, CharacterController{ .Radius = 0.3f });
            world.AddComponent(Body,
                               CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
            EXPECT_TRUE(SetGravityFrame(world, Body, stands, { "test" }));
            if (!world.HasComponent<WorldTransformHistory>(Body))
                world.AddComponent(Body, WorldTransformHistory{});
            Camera = world.CreateEntity();
            world.AddComponent(Camera, LocalTransform{});
            world.AddComponent(Camera, CameraComponent{});

            Orbit.Yaw = aim.Yaw;
            Orbit.Pitch = aim.Pitch;
            FollowRelocations(Orbit, world, Body);
            Velocity = entry.Normal * -passage.Speed;
            Partitions.Add(PersistentStoragePartition);
            CaptureWorldTransformHistory(world, Partitions, false);
        }

        World& Entities() { return Zones.Entities(); }
        const ResolvedLink& Door() { return Zones.Links().Active()[0]; }
        std::uint32_t Serial() { return RelocationSerialOf(std::as_const(Entities()), Body); }
        void SetRightingSeconds(float seconds)
        {
            Entities().GetResource<CameraRightingState>().Settings.Seconds = seconds;
        }
        CameraEffectClock Clock(double alpha) const { return { .Tick = Ticks, .Alpha = alpha, .TickSeconds = kDt }; }
        PoseLean Lean() const { return Righting.View.LeanFor(Camera); }

        void Tick()
        {
            World& world = Entities();
            LocalTransform& local = *world.TryGet<LocalTransform>(Body);
            const Vec3d from = local.Value.Position;
            local.Value.Position = from + Velocity * kDt;
            world.TryGet<WorldTransform>(Body)->Value = local.Value;
            const std::uint32_t before = Serial();
            AdvanceLinkCrossing(world, nullptr, Body, from, local.Value.Position);
            if (Serial() != before)
                Velocity = (Serial() % 2 == 1 ? Door().AToB : Door().BToA).Rotation.RotateVector(Velocity);
            CaptureWorldTransformHistory(world, Partitions, false);
            SetFrameRelocationsTicksRun(world, ++Ticks);
        }

        // As the top of the engine's Update phase does: the body leans while its camera rights itself.
        void RightBody(double alpha)
        {
            World& world = Entities();
            AdvancePresentationLeans(
                world, { .DeltaSeconds = kDt, .Alpha = alpha, .SimulationSeconds = Clock(alpha).Seconds() },
                world.GetResource<CameraRightingState>().Settings.Seconds, Logging.GetLogger<PresentationLeans>());
        }

        // A frame `alpha` into the last tick, as the orbit system places it; the frame's record ends with it.
        Transform3f Draw(double alpha)
        {
            World& world = Entities();
            RightBody(alpha);
            FollowRelocations(Orbit, world, Body);
            const SpringArmEnd end = Arm.Extend(PhysicsQueries(EmptyPhysics), ActiveLinksOf(world), nullptr,
                                                OrbitReach(world, Orbit, Righting, Body, Camera, Clock(alpha)), kDt);
            ClearFrameRelocations(world);
            return Transform3f{ end.Position, end.Rotation, Vec3d::One() };
        }

        // `camera` in the space of the side the body is drawn on, whichever side its boom put it.
        Transform3f AsTheBodySees(double alpha, const Transform3f& camera)
        {
            const bool bodyIsPast = PresentationSampleOf(Entities(), Body, alpha).Serial % 2 == 1;
            const bool cameraIsPast = camera.Position.X > kBetweenTheEnds;
            if (bodyIsPast == cameraIsPast)
                return camera;
            return bodyIsPast ? Door().AToB * camera : Door().BToA * camera;
        }

        // `camera` in the space of the link's far side, whichever side its boom put it.
        Transform3f AsTheFarSideSees(const Transform3f& camera)
        {
            return camera.Position.X > kBetweenTheEnds ? camera : Door().AToB * camera;
        }

        // How far a boom with `left` of the read lean still on it can turn in one frame.
        float MostTurnedInAFrame() const
        {
            const BoomLean& read = Righting.Read;
            const float wholeLean = std::abs(read.Aim.Yaw) + std::abs(read.Aim.Pitch) + std::abs(read.Roll);
            return wholeLean * kSteepestEase / (kRightingSeconds / kDt * kFramesPerTick) + kRoundingMargin;
        }

        float CrossedAt() { return std::as_const(Entities()).TryGet<WorldTransformHistory>(Body)->CrossedAt; }

        void TickUntilCrossed()
        {
            for (int tick = 0; tick < 60 && Serial() == 0; ++tick)
            {
                (void)Draw(0.5);
                Tick();
            }
            ASSERT_EQ(Serial(), 1u);
        }

        LoggingProvider Logging;
        LinkedZones Zones;
        StoragePartitionSet Partitions;
        EntityId Body;
        EntityId Camera;
        OrbitCameraState Orbit;
        OrbitRighting Righting;
        SpringArm Arm;
        PhysicsWorld EmptyPhysics;
        Vec3d Velocity;
        std::uint64_t Ticks = 0;
    };

    // A drawn frame after the crossing, in the space the body is drawn in.
    struct DrawnFrame
    {
        double SinceCrossing = 0.0;
        Transform3f Camera;
        bool Leaning = false;
    };

    std::vector<DrawnFrame> FramesAfterCrossing(OrbitTraveller& traveller)
    {
        traveller.TickUntilCrossed();
        const double crossedAt = (static_cast<double>(traveller.Ticks - 1) + traveller.CrossedAt()) * kDt;
        std::vector<DrawnFrame> frames;
        for (int tick = 0; tick < 30; ++tick)
        {
            for (int frame = 0; frame < kFramesPerTick; ++frame)
            {
                const double alpha = (frame + 0.5) / kFramesPerTick;
                const Transform3f camera = traveller.AsTheBodySees(alpha, traveller.Draw(alpha));
                const double drawnAt = (static_cast<double>(traveller.Ticks - 1) + alpha) * kDt;
                if (drawnAt > crossedAt)
                    frames.push_back({ drawnAt - crossedAt, camera, !traveller.Lean().IsSettled() });
            }
            traveller.Tick();
        }
        return frames;
    }
    // The same body, its orbit camera placed by OrbitCameraSystem as the schedule runs it.
    struct SystemTraveller : OrbitTraveller
    {
        SystemTraveller(const Passage& passage, const AimAngles& aim, float rightingSeconds)
            : OrbitTraveller(passage, aim)
        {
            SetRightingSeconds(rightingSeconds);
            SetLocalControlSubject(Entities(), Body);
            Entities().AddResource<OrbitCameraState>(Orbit);
            System.Physics = &EmptyPhysics;
        }

        // A frame `alpha` into the last tick, the camera's own transform; the frame's record ends with it.
        Transform3f DrawBySystem(double alpha)
        {
            World& world = Entities();
            RightBody(alpha);
            FixedSimulationLoop& clock = Runtime.GetSimulationClock();
            while (clock.GetTickIndex() < Ticks)
                clock.EndFixedTick();
            FrameUpdateContext frame{ .Config = Config,
                                      .Runtime = Runtime,
                                      .Input = Input,
                                      .WallDeltaSeconds = kDt,
                                      .Presentation = { .Alpha = alpha },
                                      .Entities = world,
                                      .Partitions = Partitions };
            System.FrameUpdate(frame);
            ClearFrameRelocations(world);
            return world.TryGet<LocalTransform>(world.GetResource<ActiveCameraService>().GetActive())->Value;
        }

        EngineConfig Config;
        RuntimeFrameLoop Runtime;
        InputFrame Input;
        OrbitCameraSystem System;
    };

    // What the system draws each frame for `seconds` after a body's crossing, in the body's space.
    std::vector<DrawnFrame> FramesBySystemAfterCrossing(const Passage& passage, const AimAngles& aim,
                                                        float rightingSeconds)
    {
        SystemTraveller traveller(passage, aim, rightingSeconds);
        for (int tick = 0; tick < 60 && traveller.Serial() == 0; ++tick)
        {
            (void)traveller.DrawBySystem(0.5);
            traveller.Tick();
        }
        EXPECT_EQ(traveller.Serial(), 1u);
        const double crossedAt = (static_cast<double>(traveller.Ticks - 1) + traveller.CrossedAt()) * kDt;
        std::vector<DrawnFrame> frames;
        for (int tick = 0; tick < 60; ++tick)
        {
            for (int frame = 0; frame < kFramesPerTick; ++frame)
            {
                const double alpha = (frame + 0.5) / kFramesPerTick;
                const Transform3f camera = traveller.AsTheBodySees(alpha, traveller.DrawBySystem(alpha));
                const double drawnAt = (static_cast<double>(traveller.Ticks - 1) + alpha) * kDt;
                if (drawnAt > crossedAt)
                    frames.push_back({ drawnAt - crossedAt, camera });
            }
            traveller.Tick();
        }
        return frames;
    }

}

TEST(PlatformerOrbitRighting, ALeanIsReadAsTheOrbitsAnglesWithItsPitchWithinTheLimits)
{
    constexpr AimAngles kUpright{ 0.4f, -0.45f };
    const Vec3d pivot(1.0f, 2.0f, 3.0f);
    struct Case
    {
        const char* Name;
        Quatf Turn;
        float Pitch;
        float Roll;
    };
    const Case cases[] = {
        { "settled", Quatf::Identity(), -0.45f, 0.0f },
        { "rolled about where it looks", Quatf::FromAxisAngle(Vec3d::Backward(), 1.2f), -0.45f, 1.2f },
        { "pitched past the top", Quatf::FromAxisAngle(Vec3d::Right(), 1.0f), 0.2f, 0.0f },
        { "pitched past straight up", Quatf::FromAxisAngle(Vec3d::Right(), 2.1f), 0.2f, kHalfTurn },
        { "pitched past the bottom", Quatf::FromAxisAngle(Vec3d::Right(), -1.0f), -1.2f, 0.0f },
        // Looking back past straight down reads as looking the other way, rolled over.
        { "pitched past straight down", Quatf::FromAxisAngle(Vec3d::Right(), -1.9f), -(kHalfTurn - 2.35f), kHalfTurn },
        { "rolled and pitched past the top",
          Quatf::FromAxisAngle(Vec3d::Right(), 1.0f) * Quatf::FromAxisAngle(Vec3d::Backward(), 0.6f), 0.2f, 0.6f },
    };
    for (const Case& c : cases)
    {
        SCOPED_TRACE(c.Name);
        const BoomLean lean = BoomLeanOf(kUpright, c.Turn, kOrbitLimits);
        const Transform3f carried = LeanedBoom({}, pivot, kUpright, lean, 1.0f, kOrbitLimits);
        EXPECT_EQ(carried.Position, pivot);
        EXPECT_NEAR(Pitch(carried), c.Pitch, 1e-4f);
        EXPECT_NEAR(std::abs(Roll(carried)), c.Roll, 1e-4f);
        EXPECT_LE(std::abs(lean.Aim.Yaw), kHalfTurn) << "the yaw the shorter way round";
        const Transform3f upright = LeanedBoom({}, pivot, kUpright, lean, 0.0f, kOrbitLimits);
        EXPECT_EQ(upright.Rotation, OrbitBoom({}, pivot, kUpright).Rotation) << "none left is the upright boom";
    }
}

TEST(PlatformerOrbitRighting, TheFirstFrameBeyondATiltedLinkIsThePictureCarriedThroughIt)
{
    int rolled = 0;
    int compared = 0;
    for (float yaw = -kHalfTurn; yaw < kHalfTurn; yaw += 0.25f)
        for (const float pitch : { -0.45f, -0.9f })
        {
            SCOPED_TRACE(::testing::Message() << "yaw " << yaw << ", pitch " << pitch);
            OrbitTraveller traveller(FloorToWall(), { yaw, pitch });
            traveller.TickUntilCrossed();
            const double before = traveller.CrossedAt() - 1.0e-3;
            const double after = traveller.CrossedAt() + 1.0e-3;
            const Transform3f carried = traveller.Door().AToB * traveller.AsTheBodySees(before, traveller.Draw(before));
            if (Pitch(carried) < traveller.Orbit.MinPitch + kClearOfPitchLimit
                || Pitch(carried) > traveller.Orbit.MaxPitch - kClearOfPitchLimit)
                continue;
            const Transform3f first = traveller.AsTheBodySees(after, traveller.Draw(after));
            EXPECT_LT((first.Position - carried.Position).Magnitude(), kMetresOfCarrying);
            EXPECT_LT(AngleBetween(first.Rotation, carried.Rotation), kRadiansOfCarrying);
            rolled += std::abs(Roll(first)) > 0.5f ? 1 : 0;
            ++compared;
        }
    EXPECT_GT(compared, 20) << "enough aims were clear of the limits for this to compare anything";
    EXPECT_GT(rolled, 4) << "enough of them rolled to show the roll is kept";
}

TEST(PlatformerOrbitRighting, TheBoomStaysWithinItsPitchLimitsAndEndsUprightOnTime)
{
    for (const Passage& passage : Tilted())
        for (const AimAngles& aim : kAims)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            OrbitTraveller traveller(passage, aim);
            const std::vector<DrawnFrame> frames = FramesAfterCrossing(traveller);
            const float mostTurned = traveller.MostTurnedInAFrame();
            ASSERT_FALSE(frames.empty());
            EXPECT_TRUE(frames.front().Leaning);
            for (std::size_t i = 0; i < frames.size(); ++i)
            {
                const DrawnFrame& frame = frames[i];
                EXPECT_GE(Pitch(frame.Camera), traveller.Orbit.MinPitch - 1e-4f) << frame.SinceCrossing << " s on";
                EXPECT_LE(Pitch(frame.Camera), traveller.Orbit.MaxPitch + 1e-4f) << frame.SinceCrossing << " s on";
                EXPECT_EQ(frame.Leaning, frame.SinceCrossing < kRightingSeconds) << frame.SinceCrossing << " s on";
                if (!frame.Leaning)
                {
                    EXPECT_NEAR(Roll(frame.Camera), 0.0f, 1e-4f) << "upright";
                }
                if (i > 0)
                {
                    EXPECT_LT(AngleBetween(frames[i - 1].Camera.Rotation, frame.Camera.Rotation), mostTurned)
                        << "no jump " << frame.SinceCrossing << " s on";
                }
            }
        }
}

TEST(PlatformerOrbitRighting, AnUprightLinkPlacesTheCameraAsItDidWithoutRighting)
{
    const std::vector<Passage> upright = { { "wall to wall", ApertureAt(kEntryAt, 0, 0), ApertureAt(kExitAt, 0, 90) },
                                           { "floor to ceiling", ApertureAt(kEntryAt, 90, 0),
                                             ApertureAt(kExitAt, -90, 0), 9.0f } };
    for (const Passage& passage : upright)
        for (const AimAngles& aim : kAims)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            OrbitTraveller righted(passage, aim);
            OrbitTraveller plain(passage, aim);
            plain.SetRightingSeconds(0.0f);
            for (int tick = 0; tick < 20; ++tick)
            {
                righted.Tick();
                plain.Tick();
                for (const double alpha : { 0.1, 0.35, 0.6, 0.95 })
                {
                    EXPECT_EQ(righted.Draw(alpha), plain.Draw(alpha));
                    EXPECT_TRUE(righted.Lean().IsSettled());
                }
            }
            EXPECT_EQ(righted.Serial(), 1u);
        }
}

TEST(PlatformerOrbitRighting, WithNoTimeToRightInTheBoomTurnsAtThePlane)
{
    OrbitTraveller traveller(FloorToWall(), kAims[0]);
    traveller.SetRightingSeconds(0.0f);
    traveller.TickUntilCrossed();
    for (const double alpha : { 0.05, 0.3, 0.6, 0.99 })
    {
        const Transform3f camera = traveller.AsTheBodySees(alpha, traveller.Draw(alpha));
        EXPECT_TRUE(traveller.Lean().IsSettled());
        EXPECT_NEAR(Roll(camera), 0.0f, 1e-4f);
    }
}

TEST(PlatformerOrbitRighting, ACrossingTakenBackDropsIt)
{
    OrbitTraveller traveller(FloorToWall(), kAims[0]);
    traveller.TickUntilCrossed();
    traveller.Tick();
    (void)traveller.Draw(0.5);
    ASSERT_FALSE(traveller.Lean().IsSettled());
    traveller.Entities().TryGet<RelocationSerial>(traveller.Body)->Value = 0;
    (void)traveller.Draw(0.6);
    EXPECT_TRUE(traveller.Lean().IsSettled());
}

TEST(PlatformerOrbitRighting, ALeanAboutAnyLevelAxisEasesOutWithoutJumpingTheBoomsPitch)
{
    constexpr int kSteps = 120;
    constexpr int kAxes = 32;
    const float mostPitchPerStep = (kOrbitLimits.Max - kOrbitLimits.Min) * kSteepestEase / kSteps + kRoundingMargin;
    int swept = 0;
    for (float uprightPitch = kOrbitLimits.Min; uprightPitch <= kOrbitLimits.Max + 1.0e-4f; uprightPitch += 0.1f)
        for (int axis = 0; axis < kAxes; ++axis)
            for (const float turn : { kHalfTurn, -kHalfTurn, kHalfTurn / 2.0f, -kHalfTurn / 2.0f })
            {
                const float offRight = 2.0f * kHalfTurn * static_cast<float>(axis) / kAxes;
                SCOPED_TRACE(::testing::Message() << "upright pitch " << uprightPitch << ", axis " << offRight
                                                  << " off the right, turned " << turn);
                const AimAngles aim{ 0.4f, uprightPitch };
                const Quatf uprightRotation = OrbitBoom({}, Vec3d::Zero(), aim).Rotation;
                const Vec3d right = uprightRotation.RotateVector(Vec3d::Right());
                const Vec3d level = Quatf::FromAxisAngle(Vec3d::Up(), offRight).RotateVector(right);
                const Quatf inView = uprightRotation.Conjugate() * Quatf::FromAxisAngle(level, turn) * uprightRotation;
                const BoomLean lean = BoomLeanOf(aim, inView, kOrbitLimits);
                const float wholeLean = std::abs(lean.Aim.Yaw) + std::abs(lean.Aim.Pitch) + std::abs(lean.Roll);
                const float mostPerStep = wholeLean * kSteepestEase / kSteps + kRoundingMargin;
                Transform3f previous = LeanedBoom({}, Vec3d::Zero(), aim, lean, 1.0f, kOrbitLimits);
                for (int step = 1; step <= kSteps; ++step)
                {
                    const float left = 1.0f - ShareEasedOff(step, kSteps);
                    const Transform3f boom = LeanedBoom({}, Vec3d::Zero(), aim, lean, left, kOrbitLimits);
                    EXPECT_GE(Pitch(boom), kOrbitLimits.Min - 1.0e-4f);
                    EXPECT_LE(Pitch(boom), kOrbitLimits.Max + 1.0e-4f);
                    EXPECT_LT(std::abs(Pitch(boom) - Pitch(previous)), mostPitchPerStep) << "step " << step;
                    EXPECT_LT(AngleBetween(previous.Rotation, boom.Rotation), mostPerStep) << "step " << step;
                    previous = boom;
                }
                EXPECT_LT(AngleBetween(previous.Rotation, uprightRotation), 1.0e-5f) << "ends on the upright boom";
                ++swept;
            }
    EXPECT_EQ(swept, 15 * kAxes * 4);
}

TEST(PlatformerOrbitRighting, OrbitCameraSystemRightsTheBoomOverTheSettingsTime)
{
    const Passage passage = FloorToWall();
    for (const AimAngles& aim : { kAims[0], kAims[6] })
    {
        const std::vector<DrawnFrame> plain = FramesBySystemAfterCrossing(passage, aim, 0.0f);
        ASSERT_FALSE(plain.empty());
        for (const float seconds : { 0.1f, kRightingSeconds, 0.6f })
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", " << seconds << " s");
            const std::vector<DrawnFrame> righted = FramesBySystemAfterCrossing(passage, aim, seconds);
            ASSERT_EQ(righted.size(), plain.size());
            int leaning = 0;
            int upright = 0;
            for (std::size_t i = 0; i < righted.size(); ++i)
            {
                const float apart = AngleBetween(righted[i].Camera.Rotation, plain[i].Camera.Rotation);
                if (righted[i].SinceCrossing < seconds * kEarlyInTheEase)
                {
                    EXPECT_GT(apart, kVisiblyLeaning) << righted[i].SinceCrossing << " s on";
                    ++leaning;
                }
                else if (righted[i].SinceCrossing > seconds)
                {
                    EXPECT_LT(apart, kRoundingMargin) << righted[i].SinceCrossing << " s on";
                    EXPECT_LT((righted[i].Camera.Position - plain[i].Camera.Position).Magnitude(), kRoundingMargin);
                    ++upright;
                }
            }
            EXPECT_GT(leaning, 0);
            EXPECT_GT(upright, 0);
        }
    }
}

TEST(PlatformerOrbitRighting, TheCameraStaysOutOfTheWallWhileTheCarriedPivotIsStillInIt)
{
    // Falling into a floor and coming out of a wall puts the carried pivot a body's height behind the exit's plane.
    int inTheHall = 0;
    for (const AimAngles& aim : kAims)
    {
        SCOPED_TRACE(::testing::Message() << "yaw " << aim.Yaw << ", pitch " << aim.Pitch);
        OrbitTraveller traveller(FloorToWall(), aim);
        traveller.TickUntilCrossed();
        const ApertureFrame& exit = traveller.Door().FrameB;
        for (const double since : { 1.0e-3, 0.05, 0.1, 0.2 })
        {
            const double alpha = traveller.CrossedAt() + since;
            const Transform3f camera = traveller.Draw(alpha);
            const Vec3d bodyDrawn = PresentationSampleOf(traveller.Entities(), traveller.Body, alpha).Pose.Position;
            const Vec3d carriedPivot = bodyDrawn + Vec3d{ 0.0f, traveller.Orbit.PivotHeight, 0.0f }
                + traveller.Lean().Offset;
            ASSERT_LT((carriedPivot - exit.Origin).Dot(exit.Normal), 0.0f) << "the carried pivot is in the wall";
            if (camera.Position.X > kBetweenTheEnds)
            {
                EXPECT_GE((camera.Position - exit.Origin).Dot(exit.Normal), 0.0f) << "not in the wall";
                ++inTheHall;
            }
        }
    }
    EXPECT_GT(inTheHall, 0) << "a camera was placed in the hall to check";
}

TEST(PlatformerOrbitRighting, TheOrbitsBoomIsTurnedAsItAlwaysWas)
{
    for (const AimAngles& aim : kAims)
    {
        const Quatf before =
            Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw) * Quatf::FromAxisAngle(Vec3d::Right(), aim.Pitch);
        EXPECT_EQ(OrbitBoom({}, Vec3d::Zero(), aim).Rotation, before) << "yaw " << aim.Yaw << ", pitch " << aim.Pitch;
    }
}

namespace
{
    // Every frame from a body's crossing until it has stepped back through the link `secondsOut` later, and
    // a little after, as the link's far side sees it; the frame each crossing is first drawn at.
    struct OutAndBack
    {
        std::vector<Transform3f> Frames;
        // How far each frame's boom could turn by its own ease.
        std::vector<float> MostTurned;
        std::size_t FirstBack = 0;
    };

    OutAndBack StepOutAndBack(OrbitTraveller& traveller, double secondsOut)
    {
        traveller.TickUntilCrossed();
        OutAndBack seen;
        const std::uint64_t turnBackAt = traveller.Ticks + static_cast<std::uint64_t>(secondsOut / kDt);
        for (int tick = 0; tick < 40; ++tick)
        {
            for (int frame = 0; frame < kFramesPerTick; ++frame)
            {
                const double alpha = (frame + 0.5) / kFramesPerTick;
                seen.Frames.push_back(traveller.AsTheFarSideSees(traveller.Draw(alpha)));
                seen.MostTurned.push_back(traveller.MostTurnedInAFrame());
                const bool drawnBack = PresentationSampleOf(traveller.Entities(), traveller.Body, alpha).Serial == 2;
                if (drawnBack && seen.FirstBack == 0)
                    seen.FirstBack = seen.Frames.size() - 1;
            }
            if (traveller.Ticks == turnBackAt)
                traveller.Velocity = -traveller.Velocity;
            traveller.Tick();
        }
        return seen;
    }
}

TEST(PlatformerOrbitRighting, ASecondTiltedCrossingMidEaseGoesOnFromThePictureDrawn)
{
    int compared = 0;
    for (const AimAngles& aim : kAims)
    {
        SCOPED_TRACE(::testing::Message() << "yaw " << aim.Yaw << ", pitch " << aim.Pitch);
        OrbitTraveller traveller(WallToFloor(), aim);
        const OutAndBack seen = StepOutAndBack(traveller, 0.1);
        ASSERT_EQ(traveller.Serial(), 2u);
        ASSERT_GT(seen.FirstBack, 0u);
        const Transform3f& last = seen.Frames[seen.FirstBack - 1];
        const Transform3f& first = seen.Frames[seen.FirstBack];
        // A picture carried back past the orbit's pitch limits is pitched back to them, as at the first plane.
        const float carriedPitch = Pitch(traveller.Door().BToA * last);
        if (carriedPitch < kOrbitLimits.Min + kClearOfPitchLimit
            || carriedPitch > kOrbitLimits.Max - kClearOfPitchLimit)
            continue;
        const float mostTurned = std::max(seen.MostTurned[seen.FirstBack - 1], seen.MostTurned[seen.FirstBack]);
        EXPECT_LT(AngleBetween(last.Rotation, first.Rotation), mostTurned) << "no jump at the second plane";
        ++compared;
    }
    EXPECT_GT(compared, 3);
}

TEST(PlatformerOrbitRighting, SteeringMidEaseKeepsTheLeanReadOnceOffTheNewAim)
{
    OrbitTraveller traveller(WallToFloor(), { 0.7f, -0.45f });
    traveller.TickUntilCrossed();
    traveller.Tick();
    (void)traveller.Draw(0.5);
    ASSERT_FALSE(traveller.Lean().IsSettled());
    const BoomLean read = traveller.Righting.Read;
    const Quatf turnRead = traveller.Righting.TurnRead;
    ASSERT_GT(std::abs(read.Aim.Yaw) + std::abs(read.Roll), 0.1f) << "a lean with a yaw or roll to keep";
    for (int frame = 1; frame < 12; ++frame)
    {
        traveller.Orbit.Yaw += 0.03f;
        traveller.Orbit.Pitch = std::min(traveller.Orbit.Pitch + 0.05f, traveller.Orbit.MaxPitch);
        const double alpha = 0.5 + 0.04 * frame;
        const Transform3f boom = traveller.AsTheBodySees(alpha, traveller.Draw(alpha));
        const float left = traveller.Righting.View.EasingFor(traveller.Camera).Left;
        ASSERT_GT(left, 0.0f);
        EXPECT_EQ(traveller.Righting.TurnRead, turnRead) << "read once";
        const Vec3d pitchYawRoll = boom.Rotation.ToPitchYawRoll();
        const float yawOff = std::remainder(pitchYawRoll.Y - traveller.Orbit.Yaw, 2.0f * kHalfTurn);
        EXPECT_NEAR(std::remainder(yawOff - read.Aim.Yaw * left, 2.0f * kHalfTurn), 0.0f, 1e-3f);
        EXPECT_NEAR(std::remainder(pitchYawRoll.Z - read.Roll * left, 2.0f * kHalfTurn), 0.0f, 1e-3f);
        const float pitch = std::clamp(traveller.Orbit.Pitch + read.Aim.Pitch * left, traveller.Orbit.MinPitch,
                                       traveller.Orbit.MaxPitch);
        EXPECT_NEAR(pitchYawRoll.X, pitch, 1e-3f) << "the pitch held within the limits off the new aim";
    }
}

namespace
{
    struct Pictured
    {
        Transform3f Camera;
        AimAngles Orbit;
        std::uint32_t Serial = 0;
        bool Leaning = false;
    };

    // Off kAims, where a picture is carried exactly half a turn over and rounding picks which way it unrolls.
    std::vector<AimAngles> AimsOffTheHalfTurn()
    {
        std::vector<AimAngles> aims(std::begin(kAims), std::end(kAims));
        for (AimAngles& aim : aims)
            aim.Yaw += 0.1f;
        return aims;
    }

    // Every frame of the crossing, in the axes of the body that makes it.
    std::vector<Pictured> PicturesInTheBodysAxes(const Passage& passage, const AimAngles& aim, const Quatf& stands)
    {
        OrbitTraveller traveller(Turned(passage, stands), aim, stands);
        const GravityFrame frame{ stands };
        std::vector<Pictured> pictures;
        for (int tick = 0; tick < 40; ++tick)
        {
            traveller.Tick();
            for (const double alpha : { 0.13, 0.45, 0.8 })
            {
                const Transform3f camera = traveller.Draw(alpha);
                pictures.push_back({ { WorldToFrame(frame, camera.Position), WorldToFrame(frame, camera.Rotation), Vec3d::One() },
                                     { traveller.Orbit.Yaw, traveller.Orbit.Pitch },
                                     traveller.Serial(),
                                     !traveller.Lean().IsSettled() });
            }
        }
        return pictures;
    }

    // True when some frame leaned.
    bool ExpectTheSamePictures(const Passage& passage, const AimAngles& aim, const Quatf& stands)
    {
        const std::vector<Pictured> floor = PicturesInTheBodysAxes(passage, aim, Quatf::Identity());
        const std::vector<Pictured> wall = PicturesInTheBodysAxes(passage, aim, stands);
        EXPECT_EQ(floor.back().Serial, 1u);
        bool leaned = false;
        for (std::size_t i = 0; i < floor.size(); ++i)
        {
            EXPECT_EQ(wall[i].Serial, floor[i].Serial) << i;
            EXPECT_EQ(wall[i].Leaning, floor[i].Leaning) << i;
            EXPECT_NEAR(std::remainder(wall[i].Orbit.Yaw - floor[i].Orbit.Yaw, 2.0f * kHalfTurn), 0.0f, 2.0e-3f) << i;
            EXPECT_NEAR(wall[i].Orbit.Pitch, floor[i].Orbit.Pitch, 2.0e-3f) << i;
            EXPECT_LT((wall[i].Camera.Position - floor[i].Camera.Position).Magnitude(), 0.02f) << i;
            EXPECT_LT(AngleBetween(wall[i].Camera.Rotation, floor[i].Camera.Rotation), 2.0e-3f) << i;
            leaned = leaned || wall[i].Leaning;
            if (::testing::Test::HasFailure())
                break;
        }
        return leaned;
    }
}

TEST(PlatformerOrbitRighting, OnAWallTheOrbitIsTheOneOnTheFloorOfTheTurnedScene)
{
    // Not the link between two floors, which carries every picture half a turn over.
    std::vector<Passage> passages = Tilted();
    std::erase_if(passages, [](const Passage& passage) { return std::string_view(passage.Name) == FloorToFloor().Name; });
    passages.push_back({ "wall to wall", ApertureAt(kEntryAt, 0, 0), ApertureAt(kExitAt, 0, 90) });
    for (const Passage& passage : passages)
        for (const AimAngles& aim : AimsOffTheHalfTurn())
            for (const TurnedUp& turn : TurnsOntoAnything())
            {
                SCOPED_TRACE(::testing::Message() << passage << ", " << turn.Name << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
                (void)ExpectTheSamePictures(passage, aim, *CanonicalGravityFrame(turn.Rotation));
                if (HasFailure())
                    return;
            }
}

TEST(PlatformerOrbitRighting, AnOrdinaryDoorwayRightsTheOrbitOfABodyOnAWall)
{
    const Passage doorway{ "doorway", ApertureAt(kEntryAt, 0, 0), ApertureAt(kExitAt, 0, 90) };
    int leaned = 0;
    for (const AimAngles& aim : AimsOffTheHalfTurn())
        for (const TurnedUp& turn : TurnsOntoWallsAndCeiling())
        {
            SCOPED_TRACE(::testing::Message() << turn.Name << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            const Quatf stands = *CanonicalGravityFrame(turn.Rotation);
            leaned += ExpectTheSamePictures(Turned(doorway, stands.Conjugate()), aim, stands) ? 1 : 0;
            if (HasFailure())
                return;
        }
    EXPECT_GT(leaned, 20);
}

// Its frame, its pivot and its boom go through with the body: seen through the link the camera goes straight on.
TEST(PlatformerOrbitRighting, ThroughALinkThatCarriesGravityThePictureTurnsNothing)
{
    std::vector<Passage> passages = Tilted();
    passages.push_back({ "doorway to doorway", ApertureAt(kEntryAt, 0, 0), ApertureAt(kExitAt, 0, 90) });
    std::vector<TurnedUp> frames = TurnsOntoAnything();
    frames.push_back({ "on the floor", Quatf::Identity() });
    for (Passage& passage : passages)
    {
        passage.Gravity = LinkGravity::Carried;
        for (const TurnedUp& stands : frames)
            for (const AimAngles& aim : kAims)
            {
                SCOPED_TRACE(::testing::Message() << passage << ", " << stands.Name << ", yaw " << aim.Yaw);
                const GravityFrame before{ *CanonicalGravityFrame(stands.Rotation) };
                OrbitTraveller traveller(passage, aim, before.Rotation);
                const Vec3d start = std::as_const(traveller.Entities()).TryGet<LocalTransform>(traveller.Body)->Value.Position;
                const Vec3d speed = traveller.Velocity;
                for (int tick = 0; tick < 12; ++tick)
                {
                    traveller.Tick();
                    for (int frame = 0; frame < kFramesPerTick; ++frame)
                    {
                        const double alpha = (frame + 0.5) / kFramesPerTick;
                        const Transform3f seen = traveller.AsTheFarSideSees(traveller.Draw(alpha));
                        ASSERT_TRUE(traveller.Lean().IsSettled());
                        const Vec3d body = start + speed * static_cast<float>((tick + alpha) * kDt);
                        const Transform3f boom =
                            OrbitBoom(before, body + UpOf(before) * traveller.Orbit.PivotHeight, aim);
                        const Transform3f through = traveller.Door().AToB;
                        const Vec3d camera =
                            boom.Position + boom.Rotation.RotateVector(Vec3d::Backward()) * traveller.Orbit.Distance;
                        ASSERT_LT(AngleBetween(seen.Rotation, through.Rotation * boom.Rotation), 4.5e-3f) << tick << ", " << alpha;
                        ASSERT_LT((seen.Position - through.TransformPoint(camera)).Magnitude(), 0.06f) << tick << ", " << alpha;
                    }
                }
                ASSERT_EQ(traveller.Serial(), 1u);
                EXPECT_EQ(traveller.Orbit.Yaw, aim.Yaw);
                EXPECT_EQ(traveller.Orbit.Pitch, aim.Pitch);
            }
    }
}
