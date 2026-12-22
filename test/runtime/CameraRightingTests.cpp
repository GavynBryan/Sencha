// A view whose rig crosses a link that tilts world up is drawn where the link carried
// it and eases upright: docs/gameplay/camera.md, "Righting".

#include "../support/AimThroughLink.h"
#include "../support/AngleBetween.h"
#include "../support/LinkedZonesFixture.h"

#include <camera/CameraRightingState.h>
#include <camera/PresentedFrame.h>
#include <components/CameraComponent.h>
#include <controller/Aim.h>
#include <controller/LookOrientation.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <math/Smoothing.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterMovement.h>
#include <physics/components/CharacterController.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/PresentationOffset.h>
#include <world/transform/TransformHistory.h>
#include <zone/RecentLinkExits.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>
#include <ostream>
#include <utility>
#include <vector>

using namespace aim_through_link;
using namespace linked_zones;

namespace
{
constexpr ZoneId kRoom{ 0x81 };
constexpr ZoneId kHall{ 0x82 };
constexpr PersistentEntityId kEntryAperture{ 0x10 };
constexpr PersistentEntityId kExitAperture{ 0x20 };
constexpr LinkId kDoor{ 0xd1 };
constexpr float kDt = 1.0f / 60.0f;
constexpr float kPitchLimit = 1.4f;
constexpr float kEyeHeight = 0.7f;
constexpr float kRadius = 0.3f;

Transform3f Aperture(const Vec3d& position, float pitchDegrees, float yawDegrees, float rollDegrees = 0.0f)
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
};

std::ostream& operator<<(std::ostream& out, const Passage& passage) { return out << passage.Name; }

constexpr Vec3d kEntryAt{ 0.0f, 1.0f, 0.0f };
constexpr Vec3d kExitAt{ 40.0f, 5.0f, 0.0f };

Passage FloorToWall() { return { "floor to wall", Aperture(kEntryAt, 90, 0), Aperture(kExitAt, 0, 90), 14.0f }; }
Passage WallToFloor() { return { "wall to floor", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 90, 30) }; }
Passage FloorToFloor() { return { "floor to floor", Aperture(kEntryAt, 90, 0), Aperture(kExitAt, 90, 50), 9.0f }; }
Passage WallToCeiling() { return { "wall to ceiling", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, -90, 0) }; }
Passage SlopeToWall() { return { "slope to wall", Aperture(kEntryAt, 40, 20), Aperture(kExitAt, 0, 90), 6.0f }; }
Passage WallToRolledWall() { return { "wall to rolled wall", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 90, 70) }; }
Passage WallToWall() { return { "wall to wall", Aperture(kEntryAt, 0, 0), Aperture(kExitAt, 0, 90) }; }

std::vector<Passage> Tilted()
{
    return { FloorToWall(), WallToFloor(), FloorToFloor(), WallToCeiling(), SlopeToWall(), WallToRolledWall() };
}

const AimAngles kAims[] = { { 0.0f, 0.0f },  { 2.0f, 0.5f },          { -1.1f, -0.9f },
                            { 3.0f, -1.2f }, { 0.7f, -kPitchLimit }, { -2.2f, kPitchLimit } };

// A character with a first-person camera going straight through a link at a steady speed,
// its crossing judged each tick as the traversal system judges it.
struct Traveller
{
    Traveller(const Passage& passage, const AimAngles& aim, float startInFront)
    {
        Zones.Import(kRoom, ZoneWith({ { kEntryAperture, passage.Entry, passage.Half } }));
        Zones.Import(kHall, ZoneWith({ { kExitAperture, passage.Exit, passage.Half } }));
        Zones.Author({ Link(kDoor, kRoom, kEntryAperture, kHall, kExitAperture, passage.Directions) });
        Zones.Resolve();
        World& world = Entities();
        InstallMovementVocabulary(world);

        const ApertureFrame& entry = Door().FrameA;
        const Vec3d start = entry.Origin + entry.Right * passage.Through.X + entry.Up * passage.Through.Y
            + entry.Normal * startInFront;
        const Transform3f pose{ start, Quatf::FromAxisAngle(Vec3d::Up(), aim.Yaw), Vec3d::One() };
        Pawn = world.CreateEntity();
        world.AddComponent(Pawn, LocalTransform{ pose });
        world.AddComponent(Pawn, WorldTransform{ pose });
        world.AddComponent(Pawn, CharacterController{ .Radius = kRadius });
        world.AddComponent(Pawn, LookOrientation{ .Yaw = aim.Yaw, .Pitch = aim.Pitch });
        world.AddComponent(
            Pawn, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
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
    CameraRightingState& Righting() { return Entities().GetResource<CameraRightingState>(); }
    std::uint32_t Serial() { return RelocationSerialOf(std::as_const(Entities()), Pawn); }
    const LookOrientation& Look() { return *std::as_const(Entities()).TryGet<LookOrientation>(Pawn); }
    CameraEffectClock Clock(double alpha) const { return { .Tick = Ticks, .Alpha = alpha, .TickSeconds = kDt }; }
    PoseLean Lean() { return Righting().LeanFor(Camera); }

    // Moves the body along by a tick; `cross` judges and commits its crossing.
    template <typename Cross>
    void Tick(Cross&& cross)
    {
        World& world = Entities();
        LocalTransform& local = *world.TryGet<LocalTransform>(Pawn);
        local.Value.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), Look().Yaw);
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
                Velocity = Door().AToB.Rotation.RotateVector(Velocity);
        });
    }

    // The body goes through `mapping` standing up, `shift` further, `tickFraction` of the way through the tick.
    void RelocateThrough(const Transform3f& mapping, float tickFraction, const Vec3d& shift = Vec3d::Zero())
    {
        const Vec3d at = std::as_const(Entities()).TryGet<LocalTransform>(Pawn)->Value.Position;
        RigidRelocation relocation{ .Mapping = mapping, .TickFraction = tickFraction };
        relocation.PoseMapping = PoseMappingAbout(mapping, at, TurnedLook(Look(), mapping.Rotation).YawChange);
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

    // Draws a frame `alpha` into the last tick, as the engine does; the frame's record ends with it.
    PresentedView Draw(double alpha)
    {
        World& world = Entities();
        PitchCameraUnlessDrawnBeforeTiltingCrossing(alpha);
        Righting().Update(world, Camera, Clock(alpha));
        const PresentedFrame frame = ResolvePresentedFrame(world, Camera, RenderExtent{ 1280, 720 },
                                                           PresentationTime{ .Alpha = alpha, .FrameIndex = 1 });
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
        return DrawnPastTheLink(alpha, view) ? view.Pose : Door().AToB * view.Pose;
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

    LinkedZones Zones;
    StoragePartitionSet Partitions;
    EntityId Pawn;
    EntityId Camera;
    Vec3d Velocity;
    std::uint64_t Ticks = 0;
};

void ExpectSameView(const Transform3f& a, const Transform3f& b, float metres, float radians)
{
    EXPECT_LT((a.Position - b.Position).Magnitude(), metres);
    EXPECT_LT(AngleBetween(a.Rotation, b.Rotation), radians);
}
} // namespace

TEST(CameraRighting, TheFirstFrameBeyondATiltedLinkIsTheViewCarriedThroughIt)
{
    for (const Passage& passage : Tilted())
        for (const AimAngles& aim : kAims)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            Traveller traveller(passage, aim, 0.31f);
            traveller.TickUntilCrossed();
            const double crossedAt = traveller.CrossedAt();
            ASSERT_GT(crossedAt, 0.01);
            ASSERT_LT(crossedAt, 0.99);
            const double before = crossedAt - 1.0e-3;
            const double after = crossedAt + 1.0e-3;
            const PresentedView last = traveller.Draw(before);
            const PresentedView first = traveller.Draw(after);
            ExpectSameView(traveller.BeyondTheLink(before, last), traveller.BeyondTheLink(after, first), 2.0e-3f,
                           2.0e-3f);
        }
}

TEST(CameraRighting, NoFrameOfATiltedCrossingJumpsAndItEndsOnTheUprightView)
{
    constexpr int kFramesPerTick = 16;
    for (const Passage& passage : Tilted())
        for (const AimAngles& aim : kAims)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            Traveller traveller(passage, aim, 0.31f);
            std::vector<Transform3f> drawn;
            for (int tick = 0; tick < 30; ++tick)
            {
                traveller.Tick();
                for (int frame = 0; frame < kFramesPerTick; ++frame)
                {
                    const double alpha = (frame + 0.5) / kFramesPerTick;
                    drawn.push_back(traveller.BeyondTheLink(alpha, traveller.Draw(alpha)));
                }
            }
            ASSERT_EQ(traveller.Serial(), 1u);
            // At its fastest the curve covers 1.5 of the whole in the righting time.
            const float frameShare = 1.5f / (0.3f / kDt * kFramesPerTick);
            const float mostMoved = passage.Speed * kDt / kFramesPerTick + 2.0f * kEyeHeight * frameShare + 1.0e-3f;
            const float mostTurned = std::numbers::pi_v<float> * frameShare + 1.0e-3f;
            for (std::size_t frame = 1; frame < drawn.size(); ++frame)
                ExpectSameView(drawn[frame - 1], drawn[frame], mostMoved, mostTurned);
            EXPECT_TRUE(traveller.Lean().IsSettled()) << "nothing is left of it";
        }
}

TEST(CameraRighting, AnUprightLinkDrawsTheSameBitsWithOrWithoutIt)
{
    for (const Passage& passage : { WallToWall(), Passage{ "floor to ceiling", Aperture(kEntryAt, 90, 0),
                                                           Aperture(kExitAt, -90, 0) } })
        for (const AimAngles& aim : kAims)
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            Traveller righted(passage, aim, 0.31f);
            Traveller plain(passage, aim, 0.31f);
            plain.Righting().Settings.Seconds = 0.0f;
            for (int tick = 0; tick < 12; ++tick)
            {
                righted.Tick();
                plain.Tick();
                for (const double alpha : { 0.1, 0.35, 0.6, 0.95 })
                {
                    const PresentedView a = righted.Draw(alpha);
                    const PresentedView b = plain.Draw(alpha);
                    EXPECT_TRUE(righted.Lean().IsSettled());
                    EXPECT_EQ(a.Pose, b.Pose);
                    EXPECT_EQ(a.Offset, b.Offset);
                }
            }
            EXPECT_EQ(righted.Serial(), 1u);
        }
}

TEST(CameraRighting, TheCurveIsTheSameAtAnyFrameRate)
{
    // It crosses in the seventh tick, so a slower frame first draws the crossing ticks after its own.
    const auto leanAt = [](int ticksPerFrame, double alpha, std::uint64_t tick) {
        Traveller traveller(FloorToWall(), { 0.4f, -0.3f }, 1.5f);
        (void)traveller.Draw(alpha);
        while (traveller.Ticks < tick)
        {
            for (int i = 0; i < ticksPerFrame; ++i)
                traveller.Tick();
            (void)traveller.Draw(alpha);
        }
        EXPECT_EQ(traveller.Serial(), 1u);
        return traveller.Lean();
    };
    for (const std::uint64_t tick : { 12u, 18u, 24u })
    {
        const PoseLean each = leanAt(1, 0.4, tick);
        ASSERT_FALSE(each.IsSettled());
        for (const int ticksPerFrame : { 2, 3, 6 })
        {
            const PoseLean slow = leanAt(ticksPerFrame, 0.4, tick);
            EXPECT_LT(AngleBetween(slow.Turn, each.Turn), 2e-4f) << ticksPerFrame << " ticks a frame";
            EXPECT_LT((slow.Offset - each.Offset).Magnitude(), 1e-4f) << ticksPerFrame << " ticks a frame";
        }
    }
}

// A player looking up as they cross neither breaks the picture at the plane nor is slowed after it.
TEST(CameraRighting, LookingAboutWhileItRightsMovesTheViewAsEver)
{
    Traveller traveller(FloorToWall(), { 0.4f, -0.3f }, 0.31f);
    const auto lookUp = [&](float by) {
        LookOrientation& look = *traveller.Entities().TryGet<LookOrientation>(traveller.Pawn);
        ApplyLook(look, look.Yaw, look.Pitch + by);
    };
    traveller.TickUntilCrossed();
    const double crossedAt = traveller.CrossedAt();
    const PresentedView last = traveller.Draw(crossedAt - 1.0e-3);
    lookUp(0.1f);
    const PresentedView first = traveller.Draw(crossedAt + 1.0e-3);
    ExpectSameView(traveller.BeyondTheLink(crossedAt - 1.0e-3, last),
                   traveller.BeyondTheLink(crossedAt + 1.0e-3, first), 2.0e-3f, 2.0e-3f);

    traveller.Tick();
    (void)traveller.Draw(0.5);
    const PoseLean before = traveller.Lean();
    lookUp(0.2f);
    (void)traveller.Draw(0.5);
    EXPECT_LT(AngleBetween(traveller.Lean().Turn, before.Turn), 2e-4f) << "the lean is off the new aim";
}

TEST(CameraRighting, StoppedTimeHoldsIt)
{
    Traveller traveller(FloorToWall(), {}, 0.31f);
    traveller.TickUntilCrossed();
    traveller.Tick();
    (void)traveller.Draw(0.5);
    const PoseLean held = traveller.Lean();
    ASSERT_FALSE(held.IsSettled());
    for (int frame = 0; frame < 100; ++frame)
        (void)traveller.Draw(0.5);
    EXPECT_EQ(traveller.Lean().Turn, held.Turn);
    EXPECT_EQ(traveller.Lean().Offset, held.Offset);
}

TEST(CameraRighting, WithNoTimeToRightInTheViewTurnsAtThePlane)
{
    Traveller traveller(FloorToWall(), {}, 0.31f);
    traveller.Righting().Settings.Seconds = 0.0f;
    traveller.TickUntilCrossed();
    for (const double alpha : { 0.05, 0.3, 0.6, 0.99 })
    {
        (void)traveller.Draw(alpha);
        EXPECT_TRUE(traveller.Lean().IsSettled());
    }
}

namespace
{
Traveller* MidRighting(Traveller& traveller)
{
    traveller.TickUntilCrossed();
    traveller.Tick();
    traveller.Tick();
    (void)traveller.Draw(0.5);
    EXPECT_FALSE(traveller.Lean().IsSettled());
    return &traveller;
}
} // namespace

TEST(CameraRighting, ACrossingTakenBackDropsIt)
{
    Traveller traveller(FloorToWall(), {}, 0.31f);
    MidRighting(traveller);
    World& world = traveller.Entities();
    world.TryGet<RelocationSerial>(traveller.Pawn)->Value = 0;
    (void)traveller.Draw(0.6);
    EXPECT_TRUE(traveller.Lean().IsSettled());
}

TEST(CameraRighting, ATeleportDropsIt)
{
    Traveller traveller(FloorToWall(), {}, 0.31f);
    MidRighting(traveller);
    const std::uint32_t before = traveller.Serial();
    ASSERT_EQ(PlaceEntity(traveller.Entities(), traveller.Pawn, Vec3d(3.0f, 9.0f, 2.0f)), PlacementOutcome::Placed);
    ASSERT_NE(traveller.Serial(), before);
    traveller.Tick();
    (void)traveller.Draw(0.1);
    EXPECT_TRUE(traveller.Lean().IsSettled());
}

TEST(CameraRighting, AnotherCameraTakingOverDropsIt)
{
    Traveller traveller(FloorToWall(), {}, 0.31f);
    MidRighting(traveller);
    World& world = traveller.Entities();
    const EntityId other = world.CreateEntity();
    world.AddComponent(other, LocalTransform{});
    world.AddComponent(other, CameraComponent{});
    CameraRightingState& righting = traveller.Righting();
    EXPECT_TRUE(righting.LeanFor(other).IsSettled());
    righting.Update(world, other, traveller.Clock(0.6));
    EXPECT_TRUE(righting.LeanFor(other).IsSettled());
    EXPECT_TRUE(righting.LeanFor(traveller.Camera).IsSettled());
    righting.Update(world, traveller.Camera, traveller.Clock(0.7));
    EXPECT_TRUE(righting.LeanFor(traveller.Camera).IsSettled()) << "and it does not come back";
}

namespace
{
// A camera hung from nothing, which its own system puts where the traveller's hanging camera is drawn.
struct PlacedAlongside
{
    explicit PlacedAlongside(::Traveller& traveller)
        : Traveller(traveller)
    {
        Camera = traveller.Entities().CreateEntity();
        traveller.Entities().AddComponent(Camera, LocalTransform{});
    }

    // Follows the view, then draws the traveller's frame, which ends the frame's record of crossings.
    PoseLean Frame(double alpha, EntityId rig)
    {
        Traveller.PitchCameraUnlessDrawnBeforeTiltingCrossing(alpha);
        const PresentationSample hanging = PresentationSampleOf(Traveller.Entities(), Traveller.Camera, alpha);
        Righting.Update(Traveller.Entities(),
                        { .Camera = Camera, .Rig = rig, .Pose = hanging.Pose, .Serial = hanging.Serial },
                        CameraRightingSettings{}.Seconds, Traveller.Clock(alpha));
        const PoseLean lean = Righting.LeanFor(Camera);
        (void)Traveller.Draw(alpha);
        return lean;
    }

    ::Traveller& Traveller;
    EntityId Camera;
    ViewRighting Righting;
};
} // namespace

TEST(CameraRighting, AViewItsOwnSystemPlacesOnTheRigLeansAsOneHangingFromIt)
{
    for (const Passage& passage : Tilted())
        for (const AimAngles& aim : { kAims[0], kAims[1], kAims[3] })
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << aim.Yaw << ", pitch " << aim.Pitch);
            Traveller traveller(passage, aim, 0.31f);
            PlacedAlongside placed(traveller);
            int framesLeaning = 0;
            for (int tick = 0; tick < 40; ++tick)
            {
                traveller.Tick();
                for (const double alpha : { 0.15, 0.4, 0.65, 0.9 })
                {
                    const PoseLean lean = placed.Frame(alpha, traveller.Pawn);
                    EXPECT_EQ(lean.Turn, traveller.Lean().Turn);
                    EXPECT_EQ(lean.Offset, traveller.Lean().Offset);
                    framesLeaning += lean.IsSettled() ? 0 : 1;
                }
            }
            EXPECT_EQ(traveller.Serial(), 1u);
            EXPECT_GT(framesLeaning, 0);
        }
}

TEST(CameraRighting, AViewPlacedOnAnotherRigDropsIt)
{
    Traveller traveller(FloorToWall(), {}, 0.31f);
    PlacedAlongside placed(traveller);
    for (int tick = 0; tick < 60 && traveller.Serial() == 0; ++tick)
    {
        (void)placed.Frame(0.5, traveller.Pawn);
        traveller.Tick();
    }
    ASSERT_EQ(traveller.Serial(), 1u);
    traveller.Tick();
    ASSERT_FALSE(placed.Frame(0.5, traveller.Pawn).IsSettled());
    EXPECT_TRUE(placed.Frame(0.6, placed.Camera).IsSettled());
}

namespace
{
// What a snapshot and its reconcile leave of a crossing made elsewhere: the pose, the aim, the serial
// and the turn, no record, and a history that takes the new pose at the next capture.
void ReconcileThroughWithAim(Traveller& traveller, const Transform3f& mapping, const Quatf& aimRotation)
{
    World& world = traveller.Entities();
    if (!world.HasComponent<RelocationTurns>(traveller.Pawn))
    {
        world.AddComponent(traveller.Pawn, RelocationTurns{});
        StartRelocationTurns(world, traveller.Pawn);
    }
    LookOrientation& look = *world.TryGet<LookOrientation>(traveller.Pawn);
    const TurnedAim turned = TurnedLook(look, aimRotation);
    LocalTransform& local = *world.TryGet<LocalTransform>(traveller.Pawn);
    local.Value.Position = mapping.TransformPoint(local.Value.Position);
    local.Value.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), turned.Aim.Yaw);
    world.TryGet<WorldTransform>(traveller.Pawn)->Value = local.Value;
    ApplyLook(look, turned.Aim.Yaw, turned.Aim.Pitch);
    if (!world.HasComponent<RelocationSerial>(traveller.Pawn))
        world.AddComponent(traveller.Pawn, RelocationSerial{});
    const std::uint32_t serial = ++world.TryGet<RelocationSerial>(traveller.Pawn)->Value;
    RecordRelocationTurn(*world.TryGet<RelocationTurns>(traveller.Pawn), serial,
                         { .Rotation = mapping.Rotation, .AimRotation = aimRotation });
    RequestTransformHistorySnapForSerial(world, traveller.Pawn);
}

void ReconcileThrough(Traveller& traveller, const Transform3f& mapping)
{
    ReconcileThroughWithAim(traveller, mapping, mapping.Rotation);
}

// What the drawn view's lean was at one frame after a crossing, and how long after it.
struct LeanSample
{
    double Elapsed = 0.0;
    PoseLean Lean;
};

constexpr float kQuarter = std::numbers::pi_v<float> / 2.0f;
constexpr double kRightingSeconds = CameraRightingSettings{}.Seconds;
constexpr double kWatchedSeconds = kRightingSeconds + 0.05;
// A lean turned less than this has no axis worth reading.
constexpr float kTurnWithAnAxis = 0.05f;
constexpr float kMostSpinAboutUp = 5e-3f;
constexpr float kMostWanderOfTheAxis = 2e-2f;

// Draws four frames to every tick until a little past the time the view takes to right itself, `startedAt`
// on the presentation clock.
std::vector<LeanSample> LeansAfterCrossing(Traveller& traveller, double startedAt)
{
    constexpr int kFramesPerTick = 4;
    std::vector<LeanSample> samples;
    while (traveller.Ticks * kDt < startedAt + kWatchedSeconds)
    {
        traveller.Tick();
        for (int frame = 0; frame < kFramesPerTick; ++frame)
        {
            const double alpha = (frame + 0.5) / kFramesPerTick;
            (void)traveller.Draw(alpha);
            samples.push_back({ (static_cast<double>(traveller.Ticks - 1) + alpha) * kDt - startedAt,
                                traveller.Lean() });
        }
    }
    return samples;
}

// The lean starts a quarter turn from level and only shrinks, and is settled once the righting time is up.
void ExpectTheLeanFallsFromAQuarterTurnAndSettlesOnTime(const std::vector<LeanSample>& samples)
{
    float turnRemaining = kQuarter + 1e-3f;
    for (const LeanSample& sample : samples)
    {
        EXPECT_EQ(sample.Lean.IsSettled(), sample.Elapsed >= kRightingSeconds)
            << sample.Elapsed << " s after the plane";
        const float turn = AngleBetween(sample.Lean.Turn, Quatf::Identity());
        EXPECT_LE(turn, turnRemaining + 1e-4f);
        turnRemaining = turn;
    }
}

// The lean turns about one level axis of the settled view, so the view pitches and never spins.
void ExpectTheLeanTurnsAboutOneLevelAxis(const std::vector<LeanSample>& samples, const Quatf& settledView)
{
    std::optional<Vec3d> about;
    for (const LeanSample& sample : samples)
    {
        const Quatf& turn = sample.Lean.Turn;
        if (AngleBetween(turn, Quatf::Identity()) < kTurnWithAnAxis)
            continue;
        const Vec3d inView = Vec3d(turn.X, turn.Y, turn.Z).Normalized() * (turn.W < 0.0f ? -1.0f : 1.0f);
        const Vec3d axis = settledView.RotateVector(inView);
        about = about.value_or(axis);
        EXPECT_NEAR(axis.Y, 0.0f, kMostSpinAboutUp) << "the view spins";
        EXPECT_LT((axis - *about).Magnitude(), kMostWanderOfTheAxis);
    }
}

// The drawn view goes a quarter turn about one level axis and stops there, `startedAt` on the presentation clock.
void ExpectAQuarterTurnToLevel(Traveller& traveller, double startedAt)
{
    const LookOrientation& look = traveller.Look();
    const Quatf settledView = Quatf::FromPitchYawRoll(look.Pitch, look.Yaw, 0.0f);
    EXPECT_NEAR(AngleBetween(traveller.Lean().Turn, Quatf::Identity()), kQuarter, 2e-3f);

    const std::vector<LeanSample> samples = LeansAfterCrossing(traveller, startedAt);
    ExpectTheLeanFallsFromAQuarterTurnAndSettlesOnTime(samples);
    ExpectTheLeanTurnsAboutOneLevelAxis(samples, settledView);
    EXPECT_TRUE(traveller.Lean().IsSettled());
}
} // namespace

TEST(CameraRighting, ThroughAWallTheViewPitchesAQuarterTurnAndNeverSpins)
{
    for (const Passage& passage : { WallToFloor(), WallToCeiling() })
        for (const AimAngles& aim : AimsAround({ 0.0f, 180.0f }))
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << ToDegrees(aim.Yaw) << ", pitch "
                                              << ToDegrees(aim.Pitch));
            Traveller traveller(passage, aim, 0.31f);
            traveller.TickUntilCrossed();
            const double crossedAt = traveller.CrossedAt();
            const PresentedView last = traveller.Draw(crossedAt - 1.0e-3);
            const PresentedView first = traveller.Draw(crossedAt + 1.0e-3);
            ExpectSameView(traveller.BeyondTheLink(crossedAt - 1.0e-3, last),
                           traveller.BeyondTheLink(crossedAt + 1.0e-3, first), 2.0e-3f, 2.0e-3f);
            ExpectAQuarterTurnToLevel(traveller, (static_cast<double>(traveller.Ticks - 1) + crossedAt) * kDt);
        }
}

TEST(CameraRighting, ThroughAWallNotCrossedHereTheViewPitchesAQuarterTurnAndNeverSpins)
{
    for (const Passage& passage : { WallToFloor(), WallToCeiling() })
        for (const AimAngles& aim : AimsAround({ 0.0f, 180.0f }))
        {
            SCOPED_TRACE(::testing::Message() << passage << ", yaw " << ToDegrees(aim.Yaw) << ", pitch "
                                              << ToDegrees(aim.Pitch));
            Traveller traveller(passage, aim, 5.0f);
            traveller.Tick();
            const PresentedView before = traveller.Draw(1.0);
            const ResolvedLink door = traveller.Door();
            ReconcileThroughWithAim(traveller, door.AToB, AimRotationOf(door, DockSide::A));
            CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);
            const PresentedView after = traveller.Draw(1.0);
            ExpectSameView(after.Pose, door.AToB * before.Pose, 2e-3f, 2e-3f);
            ExpectAQuarterTurnToLevel(traveller, traveller.Ticks * kDt);
        }
}

TEST(CameraRighting, ATiltedCrossingNotMadeHereStartsItFromTheTurnTheOwnerIsSent)
{
    Traveller traveller(FloorToWall(), { 0.5f, -0.2f }, 5.0f);
    traveller.Tick();
    const PresentedView before = traveller.Draw(1.0);
    const Transform3f mapping = traveller.Door().AToB;
    ReconcileThrough(traveller, mapping);
    CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);

    (void)traveller.Draw(1.0);
    const PresentedView after = traveller.Draw(1.0);
    ASSERT_FALSE(traveller.Lean().IsSettled());
    ExpectSameView(traveller.BeyondTheLink(1.0, after), mapping * before.Pose, 2e-3f, 2e-3f);
}

TEST(CameraRighting, FramesDrawnBetweenAReconcileAndTheNextCaptureAreNotLeaned)
{
    Traveller traveller(FloorToWall(), { 0.5f, -0.2f }, 5.0f);
    traveller.Tick();
    (void)traveller.Draw(1.0);
    const Transform3f mapping = traveller.Door().AToB;
    ReconcileThrough(traveller, mapping);

    PresentedView waiting;
    for (int frame = 0; frame < 3; ++frame)
    {
        waiting = traveller.Draw(1.0);
        EXPECT_TRUE(traveller.Lean().IsSettled()) << "frame " << frame;
        EXPECT_EQ(waiting.Pose, PresentationPoseOf(traveller.Entities(), traveller.Camera, 1.0)) << "frame " << frame;
    }
    CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);
    const PresentedView landed = traveller.Draw(1.0);
    ASSERT_FALSE(traveller.Lean().IsSettled());
    ExpectSameView(traveller.BeyondTheLink(1.0, landed), mapping * waiting.Pose, 2e-3f, 2e-3f);
}

TEST(CameraRighting, AnUprightCrossingNotMadeHereCarriesWhatIsLeftAcross)
{
    const Transform3f tilt{ Vec3d(3.0f, 0.0f, 1.0f), Quatf::FromAxisAngle(Vec3d::Right(), 1.5f), Vec3d::One() };
    const Transform3f turn{ Vec3d(-2.0f, 4.0f, 1.0f), Quatf::FromAxisAngle(Vec3d::Up(), 1.0f), Vec3d::One() };
    Traveller traveller(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
    traveller.Tick();
    (void)traveller.Draw(0.5);
    traveller.TickThrough(tilt, 0.3f);
    traveller.Tick();
    traveller.Tick();
    const PresentedView before = traveller.Draw(1.0);
    ASSERT_FALSE(traveller.Lean().IsSettled());

    ReconcileThrough(traveller, turn);
    CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);
    const PresentedView after = traveller.Draw(1.0);
    ASSERT_FALSE(traveller.Lean().IsSettled());
    ExpectSameView(after.Pose, turn * before.Pose, 2e-3f, 2e-3f);
}

// A client can be told of several crossings by one snapshot, and first draws its body past them all at once.
TEST(CameraRighting, BothCrossingsToldOfInOneFrameAreCarried)
{
    const Quatf links[] = { Quatf::FromPitchYawRoll(1.2f, 0.4f, 0.0f), Quatf::FromPitchYawRoll(0.0f, 0.0f, -1.5f),
                            Quatf::FromPitchYawRoll(-0.7f, 2.0f, 2.8f), Quatf::FromAxisAngle(Vec3d::Up(), 1.0f) };
    for (std::size_t first = 0; first < std::size(links); ++first)
        for (std::size_t second = 0; second < std::size(links); ++second)
        {
            SCOPED_TRACE(::testing::Message() << "link " << first << ", then link " << second);
            const Transform3f mappings[] = { Transform3f{ Vec3d(3.0f, 0.0f, 1.0f), links[first], Vec3d::One() },
                                             Transform3f{ Vec3d(-2.0f, 4.0f, 1.0f), links[second], Vec3d::One() } };
            Traveller traveller(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
            traveller.Tick();
            const PresentedView before = traveller.Draw(1.0);
            for (const Transform3f& mapping : mappings)
                ReconcileThrough(traveller, mapping);
            CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);
            const PresentedView after = traveller.Draw(1.0);
            ExpectSameView(after.Pose, mappings[1] * (mappings[0] * before.Pose), 2e-3f, 2e-3f);
        }
}

// A snapshot can tell of one crossing in the same frame as a tick makes another.
TEST(CameraRighting, ACrossingToldOfAndOneMadeInTheSameFrameAreCarried)
{
    const Transform3f told{ Vec3d(3.0f, 0.0f, 1.0f), Quatf::FromPitchYawRoll(1.2f, 0.4f, 0.0f), Vec3d::One() };
    const Transform3f made{ Vec3d(-2.0f, 4.0f, 1.0f), Quatf::FromPitchYawRoll(-0.7f, 2.0f, 2.8f), Vec3d::One() };
    for (const bool toldFirst : { true, false })
    {
        SCOPED_TRACE(toldFirst ? "told, then made" : "made, then told");
        Traveller traveller(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
        traveller.Tick();
        const PresentedView before = traveller.Draw(1.0);
        if (toldFirst)
            ReconcileThrough(traveller, told);
        // Back by what the tick moves it, so it crosses where it was drawn.
        traveller.Entities().TryGet<LocalTransform>(traveller.Pawn)->Value.Position -= traveller.Velocity * kDt;
        traveller.TickThrough(made, 0.0f);
        if (!toldFirst)
        {
            ReconcileThrough(traveller, told);
            CaptureWorldTransformHistory(traveller.Entities(), traveller.Partitions, false);
        }
        const PresentedView after = traveller.Draw(0.0);
        const Transform3f carried = toldFirst ? made * (told * before.Pose) : told * (made * before.Pose);
        ASSERT_FALSE(traveller.Lean().IsSettled());
        ExpectSameView(after.Pose, carried, 2e-3f, 2e-3f);
    }
}

// A relocation outside a tick is carried by the next capture, so it is timed as if made at the start of the next tick.
TEST(CameraRighting, ARelocationMadeBetweenTicksIsTimedByTheTickThatCarriesIt)
{
    const Transform3f mapping{ Vec3d(3.0f, 0.0f, 1.0f), Quatf::FromAxisAngle(Vec3d::Right(), 1.5f), Vec3d::One() };
    for (const int ticksInFrame : { 1, 3 })
    {
        SCOPED_TRACE(ticksInFrame);
        Traveller before(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
        Traveller first(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
        Traveller after(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
        Traveller inside(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
        for (Traveller* traveller : { &before, &first, &after, &inside })
        {
            traveller->Tick();
            (void)traveller->Draw(0.5);
        }

        before.RelocateThrough(mapping, 0.0f);
        for (int tick = 0; tick < ticksInFrame; ++tick)
            before.Tick();
        (void)before.Draw(0.5);

        first.TickThrough(mapping, 0.0f);
        for (int tick = 1; tick < ticksInFrame; ++tick)
            first.Tick();
        (void)first.Draw(0.5);

        for (int tick = 0; tick < ticksInFrame; ++tick)
            after.Tick();
        after.RelocateThrough(mapping, 0.0f);
        (void)after.Draw(0.5);
        after.Tick();
        (void)after.Draw(0.5);

        for (int tick = 0; tick < ticksInFrame; ++tick)
            inside.Tick();
        (void)inside.Draw(0.5);
        inside.TickThrough(mapping, 0.0f);
        (void)inside.Draw(0.5);

        ASSERT_FALSE(first.Lean().IsSettled());
        EXPECT_LT(AngleBetween(before.Lean().Turn, first.Lean().Turn), 1e-3f) << "before the frame's first tick";
        EXPECT_LT(AngleBetween(after.Lean().Turn, inside.Lean().Turn), 1e-3f) << "after the frame's last";
    }
}

TEST(CameraRighting, ASecondTiltedCrossingGoesOnFromWhatIsDrawn)
{
    const Quatf tilts[] = { Quatf::FromPitchYawRoll(1.2f, 0.4f, 0.0f), Quatf::FromPitchYawRoll(0.0f, 0.0f, -1.5f),
                            Quatf::FromPitchYawRoll(-0.7f, 2.0f, 2.8f), Quatf::FromAxisAngle(Vec3d::Up(), 1.0f) };
    for (const Quatf& first : tilts)
        for (const Quatf& second : tilts)
            for (const int ticksBetween : { 0, 1, 7 })
            {
                SCOPED_TRACE(ticksBetween);
                Traveller traveller(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
                const Transform3f mappings[] = { Transform3f{ Vec3d(3.0f, 0.0f, 1.0f), first, Vec3d::One() },
                                                 Transform3f{ Vec3d(-2.0f, 4.0f, 1.0f), second, Vec3d::One() } };
                traveller.Tick();
                (void)traveller.Draw(0.5);
                traveller.TickThrough(mappings[0], 0.3f);
                for (int tick = 0; tick < ticksBetween; ++tick)
                {
                    (void)traveller.Draw(0.1);
                    (void)traveller.Draw(0.5);
                    traveller.Tick();
                }
                (void)traveller.Draw(0.5);
                traveller.TickThrough(mappings[1], 0.4f);
                const PresentedView last = traveller.Draw(0.399);
                const PresentedView next = traveller.Draw(0.401);
                ExpectSameView(mappings[1] * last.Pose, next.Pose, 5e-3f, 8e-3f);
            }
}

TEST(CameraRighting, BothCrossingsOfOneFrameAreCarried)
{
    const Quatf tilt = Quatf::FromPitchYawRoll(1.2f, 0.4f, 0.0f);
    const Transform3f mapping{ Vec3d(3.0f, 0.0f, 1.0f), tilt, Vec3d::One() };
    Traveller together(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
    Traveller apart(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
    for (Traveller* traveller : { &together, &apart })
    {
        traveller->Tick();
        (void)traveller->Draw(0.5);
        traveller->TickThrough(mapping, 0.3f);
        if (traveller == &apart)
            (void)traveller->Draw(0.5);
        traveller->TickThrough(mapping, 0.3f);
    }
    // The camera was never placed past the first, so the tick of righting between them goes by its old pitch.
    ExpectSameView(together.Draw(0.6).Pose, apart.Draw(0.6).Pose, 1e-3f, 0.02f);
    EXPECT_FALSE(together.Lean().IsSettled());
}

// The capsule is moved to where it has room within what is left of the tick; the eye takes its time.
TEST(CameraRighting, WhereTheBodyIsMovedToStandUpTheEyeIsNotThrown)
{
    const Transform3f mapping{ Vec3d(3.0f, 0.0f, 1.0f), Quatf::FromAxisAngle(Vec3d::Right(), 1.5f), Vec3d::One() };
    Traveller traveller(FloorToWall(), { 0.4f, -0.5f }, 900.0f);
    traveller.Tick();
    (void)traveller.Draw(0.5);
    const Vec3d shift(0.3f, 0.6f, -0.2f);
    traveller.TickThrough(mapping, 0.5f, shift);
    Transform3f last = mapping * traveller.Draw(0.499).Pose;
    for (int step = 1; step <= 40; ++step)
    {
        const double into = 0.5 + step * 0.05;
        if (into > 1.0 && into - 0.05 <= 1.0)
            traveller.Tick();
        const Transform3f drawn = traveller.Draw(into > 1.0 ? into - 1.0 : into).Pose;
        const float most = 14.0f * kDt * 0.06f + (shift.Magnitude() + 2.0f * kEyeHeight) * 1.5f * 0.05f * kDt / 0.3f;
        EXPECT_LT((drawn.Position - last.Position).Magnitude(), most) << into;
        last = drawn;
    }
}

TEST(CameraRighting, NeitherTheAimNorTheCameraTheSimulationReadsMoves)
{
    Traveller righted(FloorToWall(), { 0.4f, -0.5f }, 0.31f);
    Traveller plain(FloorToWall(), { 0.4f, -0.5f }, 0.31f);
    plain.Righting().Settings.Seconds = 0.0f;
    int leaned = 0;
    for (int tick = 0; tick < 25; ++tick)
    {
        for (Traveller* traveller : { &righted, &plain })
        {
            traveller->Tick();
            (void)traveller->Draw(0.2);
            (void)traveller->Draw(0.7);
        }
        leaned += righted.Lean().IsSettled() ? 0 : 1;
        const Aim a = AimOf(righted.Entities(), righted.Pawn);
        const Aim b = AimOf(plain.Entities(), plain.Pawn);
        EXPECT_EQ(a.Origin, b.Origin);
        EXPECT_EQ(a.Direction, b.Direction);
        EXPECT_EQ(PresentationPoseOf(righted.Entities(), righted.Camera, 0.7),
                  PresentationPoseOf(plain.Entities(), plain.Camera, 0.7));
    }
    EXPECT_GT(leaned, 10);
}

namespace
{
// How far outside the exit's opening the eye was when it passed its plane; negative inside.
float OutsideTheOpeningAtThePlane(Traveller& traveller, const Passage& passage)
{
    constexpr int kFramesPerTick = 32;
    const ApertureFrame exit = traveller.Door().FrameB;
    float behindBefore = 0.0f;
    (void)traveller.Draw(1.0);
    while (traveller.Ticks < 60)
    {
        traveller.Tick();
        for (int frame = 0; frame < kFramesPerTick; ++frame)
        {
            const double alpha = (frame + 0.5) / kFramesPerTick;
            const Vec3d eye = traveller.BeyondTheLink(alpha, traveller.Draw(alpha)).Position;
            const float ahead = ApertureSignedDistance(exit, eye);
            if (traveller.Serial() != 0 && ahead >= 0.0f && behindBefore < 0.0f)
            {
                const Vec2d at = ApertureCoordinates(exit, eye);
                return std::max(std::abs(at.X) - passage.Half.X, std::abs(at.Y) - passage.Half.Y);
            }
            behindBefore = ahead;
        }
    }
    ADD_FAILURE() << "the eye never came out";
    return 0.0f;
}
} // namespace

// A body that fell in from standing on the rim meets the plane at 4.2 metres a second or more; from 3
// is the bound docs/gameplay/camera.md gives. No body's centre passes nearer the opening's edge than its own radius.
TEST(CameraRighting, TheEyeOfABodyThatFellInPassesTheExitInsideTheOpening)
{
    for (const float speed : { 3.0f, 4.2f, 14.0f, 40.0f })
        for (const float y : { -1.0f, 0.0f, 1.0f })
            for (const float x : { -1.0f, 0.0f, 1.0f })
            {
                Passage passage = FloorToWall();
                passage.Speed = speed;
                passage.Through = { x * (passage.Half.X - kRadius - 0.01f), y * (passage.Half.Y - kRadius - 0.01f) };
                SCOPED_TRACE(::testing::Message() << speed << " m/s, through " << x << ", " << y);
                Traveller traveller(passage, {}, 0.31f);
                EXPECT_LT(OutsideTheOpeningAtThePlane(traveller, passage), 0.0f);
            }
}

TEST(CameraRighting, TheEyeOfABodyThatWalkedIntoAWallPassesTheExitInsideTheOpening)
{
    for (Passage passage : { WallToFloor(), WallToCeiling() })
        for (const float speed : { 1.0f, 3.0f, 6.0f, 14.0f })
            for (const AimAngles& aim : kAims)
                for (const float x : { -1.0f, 0.0f, 1.0f })
                {
                    passage.Speed = speed;
                    passage.Through = { x * (passage.Half.X - kRadius - 0.01f), 0.0f };
                    SCOPED_TRACE(::testing::Message() << passage << ", " << speed << " m/s, through " << x);
                    Traveller traveller(passage, aim, 0.31f);
                    EXPECT_LT(OutsideTheOpeningAtThePlane(traveller, passage), 0.0f);
                }
}

TEST(CameraRighting, OnlyTheTravellerWhoCameOutSeesBackThroughAOneWayEnd)
{
    Passage oneWay = FloorToWall();
    oneWay.Directions = DockDirectionAToB;
    Traveller traveller(oneWay, {}, 0.31f);
    traveller.TickUntilCrossed();
    const double alpha = std::min(1.0, traveller.CrossedAt() + 0.01);
    const PresentedView out = traveller.Draw(alpha);
    EXPECT_EQ(out.CarriedThrough, kDoor);
    EXPECT_GT(ApertureSignedDistance(traveller.Door().FrameA, out.Pose.Position), 0.0f) << "drawn over the floor";

    // Another eye in the same place, whose rig did not come out there.
    World& world = traveller.Entities();
    ASSERT_NE(world.TryGetResource<RecentLinkExits>(), nullptr);
    world.GetResource<RecentLinkExits>().Forget(traveller.Pawn);
    EXPECT_FALSE(traveller.Draw(alpha).CarriedThrough.IsValid());
}
