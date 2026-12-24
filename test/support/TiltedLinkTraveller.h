#pragma once

// A character with a first-person camera going through a link at a steady speed, and frames
// drawn of it as the engine draws them: what a lean after a tilted crossing is measured on.

#include "AimThroughLink.h"
#include "AngleBetween.h"
#include "LinkedZonesFixture.h"

#include <camera/CameraRightingState.h>
#include <camera/PresentedFrame.h>
#include <components/CameraComponent.h>
#include <controller/LookOrientation.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/geometry/3d/RigidMapping.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <physics/components/CharacterController.h>
#include <time/FrameClock.h>
#include <world/GravityFrame.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/PresentationLeans.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <ostream>
#include <utility>
#include <vector>

namespace tilted_link_traveller
{
using namespace aim_through_link;
using namespace linked_zones;

inline constexpr ZoneId kRoom{ 0x81 };
inline constexpr ZoneId kHall{ 0x82 };
inline constexpr PersistentEntityId kEntryAperture{ 0x10 };
inline constexpr PersistentEntityId kExitAperture{ 0x20 };
inline constexpr LinkId kDoor{ 0xd1 };
inline constexpr float kDt = 1.0f / 60.0f;
inline constexpr float kPitchLimit = 1.4f;
inline constexpr float kEyeHeight = 0.7f;
inline constexpr float kRadius = 0.3f;

inline Transform3f Aperture(const Vec3d& position, float pitchDegrees, float yawDegrees, float rollDegrees = 0.0f)
{
    return Transform3f{ position, Quatf::FromPitchYawRollDegrees({ pitchDegrees, yawDegrees, rollDegrees }),
                        Vec3d::One() };
}

// How one link joins its ends, and how fast a body goes through it.
struct Passage
{
    const char* Name = "";
    Transform3f Entry;
    Transform3f Exit;
    float Speed = 5.0f;
    Vec2d Half{ 1.0f, 1.5f };
    // Where the body's centre meets the entry, from its middle.
    Vec2d Through{ 0.0f, 0.0f };
    std::uint32_t Directions = DockDirectionBoth;
    LinkGravity Gravity = LinkGravity::Preserved;
    // Which end of the link the entry is.
    DockSide Entered = DockSide::A;
};

inline std::ostream& operator<<(std::ostream& out, const Passage& passage) { return out << passage.Name; }

inline constexpr Vec3d kEntryAt{ 0.0f, 1.0f, 0.0f };
inline constexpr Vec3d kExitAt{ 40.0f, 5.0f, 0.0f };

inline Passage FloorToWall() { return { "floor to wall", Aperture(kEntryAt, 90, 0), Aperture(kExitAt, 0, 90), 14.0f }; }
inline Passage WallToFloor() { return { "wall to floor", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 90, 30) }; }
inline Passage FloorToFloor() { return { "floor to floor", Aperture(kEntryAt, 90, 0), Aperture(kExitAt, 90, 50), 9.0f }; }
inline Passage WallToCeiling() { return { "wall to ceiling", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, -90, 0) }; }
inline Passage SlopeToWall() { return { "slope to wall", Aperture(kEntryAt, 40, 20), Aperture(kExitAt, 0, 90), 6.0f }; }
inline Passage WallToRolledWall() { return { "wall to rolled wall", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 90, 70) }; }
inline Passage WallToWall() { return { "wall to wall", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 90) }; }

inline std::vector<Passage> Tilted()
{
    return { FloorToWall(), WallToFloor(), FloorToFloor(), WallToCeiling(), SlopeToWall(), WallToRolledWall() };
}

// Without the link between two floors: it tilts everyone exactly half a turn, and rounding picks which way they turn
// back, so two scenes need not agree on it.
inline std::vector<Passage> TiltedShortOfAHalfTurn()
{
    return { FloorToWall(), WallToFloor(), WallToCeiling(), SlopeToWall(), WallToRolledWall() };
}

// `passage` with both its ends turned by `turn`, as a level built under another up would have it.
inline Passage Turned(Passage passage, const Quatf& turn)
{
    const Transform3f about{ Vec3d::Zero(), turn, Vec3d::One() };
    passage.Entry = about * passage.Entry;
    passage.Exit = about * passage.Exit;
    return passage;
}

inline const AimAngles kAims[] = { { 0.0f, 0.0f },  { 2.0f, 0.5f },          { -1.1f, -0.9f },
                            { 3.0f, -1.2f }, { 0.7f, -kPitchLimit }, { -2.2f, kPitchLimit } };

// A character with a first-person camera going straight through a link at a steady speed,
// its crossing judged each tick as the traversal system judges it.
struct Traveller
{
    // `stands` is its gravity frame, which `aim` is measured in.
    Traveller(const Passage& passage, const AimAngles& aim, float startInFront, const Quatf& stands = Quatf::Identity())
        : Entered(passage.Entered)
    {
        Zones.Import(kRoom, ZoneWith({ { kEntryAperture, passage.Entry, passage.Half } }));
        Zones.Import(kHall, ZoneWith({ { kExitAperture, passage.Exit, passage.Half } }));
        WorldLink link = Entered == DockSide::A
            ? Link(kDoor, kRoom, kEntryAperture, kHall, kExitAperture, passage.Directions)
            : Link(kDoor, kHall, kExitAperture, kRoom, kEntryAperture, passage.Directions);
        link.Gravity = passage.Gravity;
        Zones.Author({ link });
        Zones.Resolve();
        World& world = Entities();
        InstallMovementVocabulary(world);

        const ApertureFrame& entry = *EndOf(Door(), Entered).Frame;
        const Vec3d start = entry.Origin + entry.Right * passage.Through.X + entry.Up * passage.Through.Y
            + entry.Normal * startInFront;
        const Transform3f pose{ start, StandingRotation(GravityFrame{ stands }, aim.Yaw), Vec3d::One() };
        Pawn = world.CreateEntity();
        world.AddComponent(Pawn, LocalTransform{ pose });
        world.AddComponent(Pawn, WorldTransform{ pose });
        world.AddComponent(Pawn, CharacterController{ .Radius = kRadius });
        world.AddComponent(Pawn, LookOrientation{ .Yaw = aim.Yaw, .Pitch = aim.Pitch });
        world.AddComponent(
            Pawn, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
        EXPECT_TRUE(SetGravityFrame(world, Pawn, stands, { "test" }));
        if (!world.HasComponent<WorldTransformHistory>(Pawn))
            world.AddComponent(Pawn, WorldTransformHistory{});

        Camera = world.CreateEntity();
        world.AddComponent(Camera, LocalTransform{ Transform3f{ Vec3d(0.0f, kEyeHeight, 0.0f), Quatf::Identity(),
                                                                Vec3d::One() } });
        world.AddComponent(Camera, WorldTransform{ pose });
        world.AddComponent(Camera, Parent{ Pawn });
        world.AddComponent(Camera, CameraComponent{});

        Velocity = entry.Normal * -passage.Speed;
        Partitions.Add(PersistentStoragePartition);
        CaptureWorldTransformHistory(world, Partitions, false);
    }

    World& Entities() { return Zones.Entities(); }
    const ResolvedLink& Door() { return Zones.Links().Active()[0]; }
    const Transform3f& ThroughTheDoor() { return MappingFrom(Door(), Entered); }
    CameraRightingState& Righting() { return Entities().GetResource<CameraRightingState>(); }
    std::uint32_t Serial() { return RelocationSerialOf(std::as_const(Entities()), Pawn); }
    const LookOrientation& Look() { return *std::as_const(Entities()).TryGet<LookOrientation>(Pawn); }
    GravityFrame Frame() { return GravityFrameOf(Entities(), Pawn); }
    CameraEffectClock Clock(double alpha) const { return { .Tick = Ticks, .Alpha = alpha, .TickSeconds = kDt }; }
    PoseLean Lean() { return Righting().LeanFor(Camera); }

    // Moves the body along by a tick; `cross` judges and commits its crossing.
    template <typename Cross>
    void Tick(Cross&& cross)
    {
        World& world = Entities();
        LocalTransform& local = *world.TryGet<LocalTransform>(Pawn);
        local.Value.Rotation = StandingRotation(Frame(), Look().Yaw);
        const Vec3d from = local.Value.Position;
        local.Value.Position = from + Velocity * kDt;
        world.TryGet<WorldTransform>(Pawn)->Value = local.Value;
        cross(from, local.Value.Position);
        CaptureWorldTransformHistory(world, Partitions, false);
        SetFrameRelocationsTicksRun(world, ++Ticks);
    }

    void Tick()
    {
        Tick([&](const Vec3d& from, const Vec3d& to) {
            const std::uint32_t before = Serial();
            AdvanceLinkCrossing(Entities(), nullptr, Pawn, from, to);
            if (Serial() != before)
                Velocity = ThroughTheDoor().Rotation.RotateVector(Velocity);
        });
    }

    // The body goes through `mapping` standing up, `shift` further, `tickFraction` of the way through the tick.
    void RelocateThrough(const Transform3f& mapping, float tickFraction, const Vec3d& shift = Vec3d::Zero())
    {
        const Vec3d at = std::as_const(Entities()).TryGet<LocalTransform>(Pawn)->Value.Position;
        RigidRelocation relocation{ .Mapping = mapping, .TickFraction = tickFraction };
        relocation.PoseMapping = PoseMappingAbout(mapping, at, TurnedLook(Look(), TurnInFrame(Frame(), mapping.Rotation)).YawChange,
                                                  GravityOf(Entities(), Pawn).Up);
        relocation.PoseMapping->Position += shift;
        ASSERT_EQ(RelocateEntity(Entities(), Pawn, relocation).Outcome, RelocationOutcome::Relocated);
        Velocity = mapping.Rotation.RotateVector(Velocity);
    }

    void TickThrough(const Transform3f& mapping, float tickFraction, const Vec3d& shift = Vec3d::Zero())
    {
        Tick([&](const Vec3d&, const Vec3d&) { RelocateThrough(mapping, tickFraction, shift); });
    }

    // As a first-person camera system does: the look's pitch, held while the body is drawn before a tilting crossing.
    void PitchCameraUnlessDrawnBeforeTiltingCrossing(double alpha)
    {
        World& world = Entities();
        if (!IsDrawnBeforeTiltingCrossing(world, Pawn, alpha))
            world.TryGet<LocalTransform>(Camera)->Value.Rotation =
                Quatf::FromAxisAngle(Vec3d::Right(), Look().Pitch);
    }

    PresentationTime TimeAt(double alpha) const
    {
        return { .DeltaSeconds = kDt, .Alpha = alpha, .FrameIndex = 1, .SimulationSeconds = Clock(alpha).Seconds() };
    }

    // As the top of the engine's Update phase does.
    void RightBody(double alpha)
    {
        if (RightsBodies)
            AdvancePresentationLeans(Entities(), TimeAt(alpha), Righting().Settings.Seconds,
                                     Logging.GetLogger<PresentationLeans>());
    }

    // Draws a frame `alpha` into the last tick, as the engine does; the frame's record ends with it.
    PresentedView Draw(double alpha)
    {
        World& world = Entities();
        RightBody(alpha);
        PitchCameraUnlessDrawnBeforeTiltingCrossing(alpha);
        Righting().Update(world, Camera, Clock(alpha));
        const PresentedFrame frame =
            ResolvePresentedFrame(world, Camera, RenderExtent{ 1280, 720 }, TimeAt(alpha));
        EXPECT_TRUE(frame.Valid);
        ClearFrameRelocations(world);
        return frame.View;
    }

    // Whether the frame `view` was drawn in is on the exit's side.
    bool DrawnPastTheLink(double alpha, const PresentedView& view)
    {
        const bool bodyIs = PresentationSampleOf(Entities(), Pawn, alpha).Serial != 0;
        return bodyIs != view.CarriedThrough.IsValid();
    }

    // The drawn view in the exit's space, whichever side of the link it is drawn on.
    Transform3f BeyondTheLink(double alpha, const PresentedView& view)
    {
        return DrawnPastTheLink(alpha, view) ? view.Pose : ThroughTheDoor() * view.Pose;
    }

    float CrossedAt() { return std::as_const(Entities()).TryGet<WorldTransformHistory>(Pawn)->CrossedAt; }

    // Ticks until the body has crossed, drawing each tick that has not.
    void TickUntilCrossed()
    {
        for (int tick = 0; tick < 60 && Serial() == 0; ++tick)
        {
            (void)Draw(0.5);
            Tick();
        }
        ASSERT_EQ(Serial(), 1u);
    }

    DockSide Entered;
    LoggingProvider Logging;
    LinkedZones Zones;
    StoragePartitionSet Partitions;
    EntityId Pawn;
    EntityId Camera;
    Vec3d Velocity;
    std::uint64_t Ticks = 0;
    bool RightsBodies = true;
};

// What a snapshot and its reconcile leave of a crossing made elsewhere: the pose, the aim, the serial
// and the turn, no record, and a history that takes the new pose at the next capture.
inline void ReconcileThroughWithAim(Traveller& traveller, const Transform3f& mapping, const Quatf& aimRotation,
                                    LinkGravity gravity = LinkGravity::Preserved)
{
    World& world = traveller.Entities();
    if (!world.HasComponent<RelocationTurns>(traveller.Pawn))
    {
        world.AddComponent(traveller.Pawn, RelocationTurns{});
        StartRelocationTurns(world, traveller.Pawn);
    }
    const bool carried = gravity == LinkGravity::Carried;
    const GravityFrame frame = traveller.Frame();
    const GravityFrame frameAfter = carried ? CarriedGravityFrame(frame, mapping.Rotation) : frame;
    const Quatf lookTurn = carried ? Quatf::Identity() : TurnInFrame(frame, aimRotation);
    EXPECT_TRUE(SetGravityFrame(world, traveller.Pawn, frameAfter.Rotation, { "test" }));
    LookOrientation& look = *world.TryGet<LookOrientation>(traveller.Pawn);
    const TurnedAim turned = TurnedLook(look, lookTurn);
    const Quatf before = StandingRotation(frame, look.Yaw);
    LocalTransform& local = *world.TryGet<LocalTransform>(traveller.Pawn);
    local.Value.Position = mapping.TransformPoint(local.Value.Position);
    local.Value.Rotation = StandingRotation(frameAfter, turned.Aim.Yaw);
    world.TryGet<WorldTransform>(traveller.Pawn)->Value = local.Value;
    ApplyLook(look, turned.Aim.Yaw, turned.Aim.Pitch);
    if (!world.HasComponent<RelocationSerial>(traveller.Pawn))
        world.AddComponent(traveller.Pawn, RelocationSerial{});
    RelocationSerial& told = *world.TryGet<RelocationSerial>(traveller.Pawn);
    const std::uint32_t serial = ++told.Value;
    told.LeanTurn = local.Value.Rotation.Conjugate() * mapping.Rotation * before;
    RecordRelocationTurn(*world.TryGet<RelocationTurns>(traveller.Pawn), serial,
                         { .Rotation = mapping.Rotation,
                           .AimTurnInFrame = lookTurn,
                           .NeedsRighting = NeedsRighting(mapping.Rotation, local.Value.Rotation * before.Conjugate(), UpOf(frame)) });
    RequestTransformHistorySnapForSerial(world, traveller.Pawn);
}

inline EntityId HangOn(World& world, EntityId parent, const Transform3f& local)
{
    const EntityId child = world.CreateEntity(world.GetEntityPartition(parent));
    world.AddComponent(child, LocalTransform{ local });
    world.AddComponent(child, WorldTransform{});
    world.AddComponent(child, Parent{ parent });
    return child;
}

// `count` bodies drawn between ticks, a metre apart along X.
inline std::vector<EntityId> AddDrawnBodies(World& world, std::size_t count)
{
    std::vector<EntityId> bodies;
    for (std::size_t body = 0; body < count; ++body)
    {
        const Transform3f pose{ Vec3d(static_cast<float>(body), 0.0f, 0.0f), Quatf::Identity(), Vec3d::One() };
        bodies.push_back(world.CreateEntity());
        world.AddComponent(bodies.back(), LocalTransform{ pose });
        world.AddComponent(bodies.back(), WorldTransform{ pose });
        world.AddComponent(bodies.back(), WorldTransformHistory{});
    }
    return bodies;
}

inline void RelocateStandingUp(World& world, EntityId body, const Transform3f& mapping)
{
    const Vec3d at = std::as_const(world).TryGet<LocalTransform>(body)->Value.Position;
    ASSERT_EQ(RelocateEntity(world, body, { .Mapping = mapping, .PoseMapping = PoseMappingAbout(mapping, at, 0.0f, Vec3d::Up()) })
                  .Outcome,
              RelocationOutcome::Relocated);
}

inline bool HasLean(const World& world, EntityId body)
{
    return !world.TryGet<WorldTransformHistory>(body)->Lean.IsSettled();
}

inline void ExpectSameView(const Transform3f& a, const Transform3f& b, float metres, float radians)
{
    EXPECT_LT((a.Position - b.Position).Magnitude(), metres);
    EXPECT_LT(AngleBetween(a.Rotation, b.Rotation), radians);
}
} // namespace tilted_link_traveller
