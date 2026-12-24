// The bulk character pass crossing a link: Drive records its sweeps, the
// traversal system judges them after it, and the mover carries on from the far
// side, finding support again there or falling where there is none.

#include "LinkCrossingHost.h"

#include <math/Angle.h>
#include <movement/CharacterTickStep.h>
#include <movement/CharacterRoom.h>
#include <movement/CrouchStep.h>
#include <movement/LinkCrossingLog.h>
#include <movement/LinkTraversal.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/components/CharacterCrouch.h>
#include <movement/components/CharacterFacts.h>
#include <physics/components/CharacterMoverLink.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/RelocationSerial.h>
#include <zone/CrossesZones.h>
#include <zone/WorldConnectionComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

using namespace LinkCrossingTest;

TEST(LinkTraversalBulkPass, SweepsAreRecordedOnlyWhenAsked)
{
    DoorWorld fx(Around::OpenFloors);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.Tick(walker, Vec3d(0.0f, 0.0f, 3.0f));
    EXPECT_TRUE(fx.Movers.RecordedSweeps().empty());
    fx.Movers.RecordSweeps(true);
    fx.Movers.Reconcile(fx.Runtime.Entities(), fx.Partitions);
    fx.Movers.Drive(fx.Runtime.Entities(), fx.Partitions, kDt);
    ASSERT_EQ(fx.Movers.RecordedSweeps().size(), 1u);
    EXPECT_EQ(fx.Movers.RecordedSweeps()[0].Entity, walker);
}

TEST(LinkTraversalBulkPass, TheLastLinkGoingStopsRecordingAndReleasesItsSets)
{
    DoorWorld fx(Around::OpenFloors);
    fx.PreSimulate();
    (void)fx.Sets.BuildPending();
    ASSERT_TRUE(fx.Movers.RecordsSweeps());
    ASSERT_EQ(fx.Sets.Stats().Alive, 2u);

    fx.DestroyLinks();
    fx.PreSimulate();
    EXPECT_FALSE(fx.Movers.RecordsSweeps());
    EXPECT_FALSE(fx.Sets.HoldsAny());
    EXPECT_EQ(fx.Physics.BodyCount(), 2u) << "only the level's floors";
}

TEST(LinkTraversalBulkPass, ASetRequestedButNotYetBuiltIsReleasedWhenTheLastLinkGoes)
{
    DoorWorld fx(Around::OpenFloors);
    ASSERT_TRUE(fx.Sets.Holds(kDoor));
    ASSERT_EQ(fx.Sets.Stats().Alive, 0u) << "requested, not built";

    fx.DestroyLinks();
    fx.PreSimulate();
    EXPECT_FALSE(fx.Sets.HoldsAny());
    (void)fx.Sets.BuildPending();
    EXPECT_EQ(fx.Sets.Stats().LinksBuilt, 0u) << "nothing is built for a link that is gone";
}

TEST(LinkTraversalBulkPass, ALinkMadeInAWorldThatHadNoneIsCrossed)
{
    DoorWorld fx(Around::OpenFloors);
    fx.DestroyLinks();
    fx.PreSimulate();
    fx.PreSimulate();
    ASSERT_FALSE(fx.Movers.RecordsSweeps());

    fx.AuthorLink(LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture));
    fx.PreSimulate();
    EXPECT_TRUE(fx.Movers.RecordsSweeps());
    EXPECT_TRUE(fx.Sets.Holds(kDoor));

    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
}

// Fixed logic, where projectiles fly, runs before the physics phase that also builds sets.
TEST(LinkTraversalBulkPass, ALinkMadeDuringPlayIsOpenBeforeItsFirstTick)
{
    DoorWorld fx(Around::FlushWalls);
    fx.DestroyLinks();
    fx.PreSimulate();
    fx.Bodies.SyncToPhysics(fx.Runtime.Entities(), fx.Partitions, kDt);
    ASSERT_FALSE(fx.Sets.HoldsAny());

    fx.AuthorLink(LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture));
    fx.PreSimulate();
    EXPECT_TRUE(fx.Sets.Find({ kDoor, DockSide::A }));
    EXPECT_TRUE(fx.Sets.Find({ kDoor, DockSide::B }));
    (void)fx.Sets.BuildPending();
    EXPECT_EQ(fx.Sets.Stats().LinksBuilt, 1u) << "the physics phase does not build it again";
}

// Its walls have no bodies until the physics phase syncs them, so an opening built now would be all opening.
TEST(LinkTraversalBulkPass, ALinkToAZoneThatHasJustArrivedWaitsForThatZonesBodies)
{
    DoorWorld fx(Around::FlushWalls);
    World& world = fx.Runtime.Entities();
    StoragePartitionSet withoutTheHall = fx.Partitions;
    withoutTheHall.Remove(fx.PartitionOf(kHall));
    fx.Bodies.SyncToPhysics(world, withoutTheHall, kDt);
    fx.PreSimulate();
    EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::A }));

    fx.Bodies.SyncToPhysics(world, fx.Partitions, kDt);
    fx.Bodies.EvictPartition(world, fx.PartitionOf(kHall));
    fx.PreSimulate();
    EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::A })) << "a partition evicted is not one whose bodies stand";
}

namespace
{
    bool HasRoomAgainstTheLevel(DoorWorld& fx, EntityId character)
    {
        const CharacterController shape = *std::as_const(fx.Runtime.Entities()).TryGet<CharacterController>(character);
        return CharacterHasRoomAt(fx.Physics, character, shape, Vec3d::Up(), fx.Centre(character), StaticCollisionSource{});
    }

    // Walks at the door until its centre is within `ahead` metres of the plane it is at.
    void WalkUntilWithin(DoorWorld& fx, EntityId walker, float ahead)
    {
        const auto distance = [&] {
            const LinkTraversalSystem::Straddler& at = fx.Traversal.Straddlers().front();
            return ApertureSignedDistance(at.Frame, fx.Centre(walker));
        };
        for (int tick = 0; tick < 120 && (fx.Traversal.Straddlers().empty() || distance() > ahead); ++tick)
            fx.Tick(walker, Vec3d(0.0f, -2.0f, 3.0f));
        ASSERT_FALSE(fx.Traversal.Straddlers().empty());
        ASSERT_LE(distance(), ahead);
    }
}

TEST(LinkTraversalBulkPass, ALinkRemovedUnderAStraddlerLeavesItWithRoomBesideTheWallThatReturns)
{
    for (const float lateral : { 0.0f, 0.6f })
    {
        DoorWorld fx(Around::FlushWalls);
        fx.PreSimulate();
        const EntityId walker = fx.Character(Vec3d{ lateral, 1.0f, -2 }, PersistentStoragePartition);
        WalkUntilWithin(fx, walker, 0.1f);
        ASSERT_FALSE(HasRoomAgainstTheLevel(fx, walker)) << "it stands in the opening, where the wall will be";
        const float floor = fx.Centre(walker).Y;

        fx.DestroyLinks();
        fx.PreSimulate();
        fx.Traversal.ResolveVanishedLinks();
        EXPECT_TRUE(HasRoomAgainstTheLevel(fx, walker)) << "lateral " << lateral;
        EXPECT_LT(fx.Centre(walker).Z, 0.0f) << "on the side it stood";
        EXPECT_NEAR(fx.Centre(walker).X, lateral, 0.02f) << "straight out of the wall";
        EXPECT_NEAR(fx.Centre(walker).Y, floor, 0.02f);
        EXPECT_TRUE(fx.Traversal.Straddlers().empty());
    }
}

TEST(LinkTraversalBulkPass, ALinkRemovedUnderAStraddlerThatAlreadyHasRoomDoesNotMoveIt)
{
    DoorWorld fx(Around::OpenFloors);
    fx.PreSimulate();
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    WalkUntilWithin(fx, walker, 0.1f);
    const Vec3d stood = fx.Centre(walker);

    fx.DestroyLinks();
    fx.PreSimulate();
    fx.Traversal.ResolveVanishedLinks();
    EXPECT_EQ(fx.Centre(walker), stood);
    EXPECT_TRUE(fx.Traversal.Straddlers().empty());
}

// One aperture made again elsewhere between two frames, its link under the id it had.
TEST(LinkTraversalBulkPass, AStraddlerIsLetGoWhenItsLinkComesBackWithThatEndElsewhere)
{
    DoorWorld fx(Around::FlushWalls);
    fx.PreSimulate();
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    WalkUntilWithin(fx, walker, 0.1f);

    constexpr PersistentEntityId kPlacedAgain{ 0x50 };
    fx.DestroyLinks();
    ZoneImportError error;
    ASSERT_TRUE(ImportPackageIntoPartition(fx.Runtime.Entities(), fx.Schema,
                                           ApertureAt(kPlacedAgain, Vec3d{ 2.5f, 1, 0 }, 0.0f), fx.PartitionOf(kRoom),
                                           ZoneStateScope{}, &error))
        << error.Message;
    fx.AuthorLink(LinkBetween(kDoor, kRoom, kPlacedAgain, kHall, kHallAperture));
    fx.PreSimulate();
    ASSERT_NE(fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor), nullptr);
    fx.Traversal.ResolveVanishedLinks();

    EXPECT_TRUE(fx.Traversal.Straddlers().empty());
    EXPECT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear);
    EXPECT_TRUE(HasRoomAgainstTheLevel(fx, walker));
}

TEST(LinkTraversalBulkPass, AStraddlerWhoseLinkGoesKeepsTraversalAwakeUntilItIsResolved)
{
    DoorWorld fx(Around::OpenFloors);
    fx.SetDebugDraw("world.links.traversal.debug.draw", true);
    fx.PreSimulate();
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    for (int tick = 0; tick < 60 && fx.Traversal.Straddlers().empty(); ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 3.0f));
    ASSERT_FALSE(fx.Traversal.Straddlers().empty());
    fx.PreSimulate();
    ASSERT_TRUE(fx.Draws("world.links.traversal"));

    fx.DestroyLinks();
    fx.PreSimulate();
    EXPECT_TRUE(fx.Movers.RecordsSweeps()) << "a straddler still stands at the link";
    EXPECT_FALSE(fx.Sets.HoldsAny());

    fx.Traversal.ResolveVanishedLinks();
    ASSERT_TRUE(fx.Traversal.Straddlers().empty());
    fx.PreSimulate();
    EXPECT_FALSE(fx.Movers.RecordsSweeps());
    EXPECT_FALSE(fx.Draws("world.links.traversal"));
}

TEST(LinkTraversalBulkPass, LinkDebugLinesAreClearedWhenTheLastLinkGoesAndNeverDrawnWithoutOne)
{
    DoorWorld fx(Around::OpenFloors);
    fx.SetDebugDraw("world.links.debug.draw", true);
    fx.PreSimulate();
    ASSERT_TRUE(fx.Draws("world.links"));

    fx.DestroyLinks();
    fx.PreSimulate();
    EXPECT_FALSE(fx.Draws("world.links"));
    fx.PreSimulate();
    EXPECT_FALSE(fx.Draws("world.links"));
}

TEST(LinkTraversalBulkPass, ACharacterSweptInBulkCrossesAndStandsOnTheFarFloor)
{
    DoorWorld fx(Around::OpenFloors);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);

    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
    EXPECT_LT(fx.Centre(walker).X, 39.0f) << "walked on out of the hall's door";
    EXPECT_NEAR(fx.Centre(walker).Z, 0.0f, 0.05f);
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::Stable)
        << "support is found again on arrival";
    EXPECT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear);
    EXPECT_TRUE(fx.Traversal.Straddlers().empty());
}

TEST(LinkTraversalBulkPass, ExitingOverEmptySpaceFalls)
{
    DoorWorld fx(Around::RoomFloorOnly);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);
    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::None);
    EXPECT_LT(fx.Centre(walker).Y, 0.0f);
}

TEST(LinkTraversalBulkPass, AZoneOwnedCharacterKeepsItsIdAndMoverInTheFarZone)
{
    DoorWorld fx(Around::OpenFloors);
    fx.Movers.RecordSweeps(true);
    const EntityId visitor = fx.Character(Vec3d{ 0, 1.0f, -2 }, fx.PartitionOf(kRoom));
    fx.Runtime.Entities().AddComponent<CrossesZones>(visitor);
    fx.Tick(visitor, Vec3d(0.0f, -2.0f, 0.0f));
    const CharacterMoverLink before = *fx.Runtime.Entities().TryGet<CharacterMoverLink>(visitor);
    fx.WalkForward(visitor, 120);

    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), visitor), 1u);
    EXPECT_EQ(fx.Runtime.Entities().GetEntityPartition(visitor), fx.PartitionOf(kHall));
    const CharacterMoverLink* after = fx.Runtime.Entities().TryGet<CharacterMoverLink>(visitor);
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(after->MoverSlot, before.MoverSlot) << "moved between two active zones, the mover is kept";
    EXPECT_EQ(fx.Movers.MoverCount(), 1u);
}

// A moving box stands where the hall's door lets out, which no local collision
// set holds, so nothing stops the walk. Pushing into the room's door holds the
// character on the room's side, logged once; moving the box lets the same push through.
TEST(LinkTraversalBulkPass, AnExitWithNoRoomForTheCapsuleHoldsItOnItsOwnSide)
{
    DoorWorld fx(Around::OpenFloors);
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.4f, 1.0f, 1.0f));
    box.Position = Vec3d(39.4f, 1.0f, 0.0f);
    box.Motion = BodyMotion::Kinematic;
    box.Layer = CollisionLayer::Moving;
    const PhysicsBodyId blocking = fx.Physics.AddBody(box);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);

    const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    EXPECT_GT(stats.Refusals[static_cast<std::size_t>(CrossingRefusal::ExitBlocked)], 1u);
    EXPECT_LT(fx.Centre(walker).Z, 0.0f) << "held in front of the room's door";
    const LinkCrossing& crossing = *fx.Runtime.Entities().TryGet<LinkCrossing>(walker);
    EXPECT_EQ(crossing.Phase, CrossingPhase::Overlapping);
    EXPECT_EQ(crossing.Refusal, CrossingRefusal::ExitBlocked);
    ASSERT_EQ(fx.Warnings().size(), 1u);
    EXPECT_NE(fx.Warnings()[0].find("would not have room where it comes out of aperture B"), std::string::npos)
        << fx.Warnings()[0];

    fx.Physics.RemoveBody(blocking);
    fx.WalkForward(walker, 30);
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
}

// The remainder of a fast crossing reaches a second aperture just past the hall's
// door and stops in front of it; the room check asks about that pose, not the one
// the full remainder would have reached. The box is a moving body, which no set holds.
TEST(LinkTraversalBulkPass, AnExitBlockedOnlyWhereASecondApertureStopsTheCharacterHoldsIt)
{
    DoorWorld fx(Around::OpenFloors);
    fx.AddWindowFacingTheHallDoor(0.3f);
    ASSERT_NE(fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kWindow), nullptr);
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.05f, 0.5f, 1.0f));
    box.Position = Vec3d(39.85f, 1.0f, 0.0f);
    box.Motion = BodyMotion::Kinematic;
    box.Layer = CollisionLayer::Moving;
    (void)fx.Physics.AddBody(box);
    fx.Movers.RecordSweeps(true);
    const EntityId runner = fx.Character(Vec3d{ 0, 1.0f, -0.5f }, PersistentStoragePartition);

    fx.Tick(runner, Vec3d(0.0f, 0.0f, 60.0f));

    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), runner), 0u);
    const LinkCrossing& crossing = *fx.Runtime.Entities().TryGet<LinkCrossing>(runner);
    EXPECT_EQ(crossing.Refusal, CrossingRefusal::ExitBlocked);
}

// Off to the side of the room's door, past the rectangle the capsule fits, with
// no rim to stop it: the centre walks behind the plane and stops there. After
// StrandedTicks it is put back out in front, once, and that is logged.
TEST(LinkTraversalBulkPass, ACharacterStandingBehindThePlaneInTheRimBandIsMovedOutInFront)
{
    DoorWorld fx(Around::OpenFloors);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0.85f, 1.0f, -0.4f }, PersistentStoragePartition);
    int walked = 0;
    while (fx.Centre(walker).Z <= 0.01f && walked++ < 60)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 1.0f));
    ASSERT_GT(fx.Centre(walker).Z, 0.01f);
    ASSERT_EQ(fx.Traversal.Straddlers().size(), 1u);
    const int behind = fx.Traversal.Straddlers()[0].TicksBehind;
    ASSERT_GE(behind, 1);
    const LinkCrossing& crossing = *fx.Runtime.Entities().TryGet<LinkCrossing>(walker);
    ASSERT_EQ(crossing.Phase, CrossingPhase::Overlapping);
    ASSERT_EQ(crossing.Refusal, CrossingRefusal::None);
    const Vec3d stopped = fx.Centre(walker);

    const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
    for (int tick = behind + 1; tick < LinkTraversalSystem::StrandedTicks; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    EXPECT_EQ(stats.Rescues, 0u);
    EXPECT_GT(fx.Centre(walker).Z, 0.0f);

    fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    EXPECT_EQ(stats.Rescues, 1u);
    EXPECT_LT(fx.Centre(walker).Z, 0.0f) << "put in front of the plane";
    EXPECT_NEAR(fx.Centre(walker).X, stopped.X, 1e-3f) << "straight out, where there is room";
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    const auto rescued = [&] {
        return std::ranges::count_if(fx.Warnings(), [](const std::string& line) {
            return line.find("rim band") != std::string::npos && line.find("moved out in front") != std::string::npos;
        });
    };
    EXPECT_EQ(rescued(), 1);

    for (int tick = 0; tick < 2 * LinkTraversalSystem::StrandedTicks; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    EXPECT_EQ(stats.Rescues, 1u) << "in front of the plane it is not stranded";
    EXPECT_EQ(rescued(), 1);
}

TEST(LinkTraversalBulkPass, AFlushWallWithNothingBehindItIsCrossedWalkingDeadCentre)
{
    DoorWorld fx(Around::FlushWalls);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);

    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u) << "stopped at z " << fx.Centre(walker).Z;
    EXPECT_LT(fx.Centre(walker).X, 38.0f) << "walked on out of the hall's door";
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::Stable);
    EXPECT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear);
}

// Walking in at an angle from beside the opening: the wall beside it stops the
// capsule, which slides along it into the rectangle it fits and on through.
TEST(LinkTraversalBulkPass, AFlushWallWalkedIntoOffCentreSlidesAlongTheEdgeOfTheOpeningThenCrosses)
{
    DoorWorld fx(Around::FlushWalls);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 1.6f, 1.0f, -1.5f }, PersistentStoragePartition);
    const float radius = CharacterController{}.Radius;
    bool pressedOnTheWall = false;
    for (int tick = 0; tick < 180 && RelocationSerialOf(fx.Runtime.Entities(), walker) == 0; ++tick)
    {
        fx.Tick(walker, Vec3d(-0.8f, -2.0f, 3.0f));
        const Vec3d centre = fx.Centre(walker);
        const bool besideTheOpening =
            RelocationSerialOf(fx.Runtime.Entities(), walker) == 0 && centre.X > 1.0f + radius;
        ASSERT_TRUE(!besideTheOpening || centre.Z < -radius + 0.02f)
            << "went into the wall beside the opening at tick " << tick << ", z " << centre.Z;
        pressedOnTheWall = pressedOnTheWall || (centre.X > 1.0f && centre.Z > -radius - 0.05f);
    }
    EXPECT_TRUE(pressedOnTheWall) << "never touched the wall beside the opening";
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u) << "stopped at (" << fx.Centre(walker).X
                                                                     << ", " << fx.Centre(walker).Z << ")";
}

// Half the capsule stands past the rectangle's edge: the wall there stops it.
TEST(LinkTraversalBulkPass, ACapsuleOverTheRimIsStoppedByTheWallBesideTheOpening)
{
    DoorWorld fx(Around::FlushWalls);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 1.1f, 1.0f, -1.5f }, PersistentStoragePartition);
    for (int tick = 0; tick < 90; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 3.0f));

    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    EXPECT_LT(fx.Centre(walker).Z, -CharacterController{}.Radius + 0.02f) << "entered the opening";
    EXPECT_NEAR(fx.Centre(walker).X, 1.1f, 0.05f) << "slid in with nothing pushing it sideways";
}

// A step stands just past the hall's door: walking into the room's door, the
// character climbs it while its centre is still in front of the plane.
TEST(LinkTraversalBulkPass, AStepJustBeyondTheExitIsStoodOnBeforeTheCrossingCommits)
{
    DoorWorld fx(Around::OpenFloors);
    (void)AddStaticBox(fx.Physics, Vec3d(0.15f, 0.1f, 1.0f), Vec3d(39.84f, 0.1f, 0.0f));
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 20);
    const float standing = fx.Centre(walker).Y;
    float highest = standing;
    for (int tick = 0; tick < 120 && RelocationSerialOf(fx.Runtime.Entities(), walker) == 0; ++tick)
    {
        highest = std::max(highest, fx.Centre(walker).Y);
        fx.WalkForward(walker, 1);
    }
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
    EXPECT_GT(highest, standing + 0.15f) << "reached the plane without standing on the step";
}

// A wall just past the hall's door stops the character in the room's door, as
// a wall there would, before its centre reaches the plane: no refusal holds it.
TEST(LinkTraversalBulkPass, AWallJustBeyondTheExitStopsTheCharacterBeforeItCommits)
{
    DoorWorld fx(Around::OpenFloors);
    (void)AddStaticBox(fx.Physics, Vec3d(0.15f, 1.5f, 1.0f), Vec3d(39.84f, 1.5f, 0.0f));
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);

    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    EXPECT_LT(fx.Centre(walker).Z, 0.0f) << "its centre passed the plane";
    const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
    EXPECT_EQ(stats.Refusals[static_cast<std::size_t>(CrossingRefusal::ExitBlocked)], 0u)
        << "held by the room check, not stopped by the wall";
}

// What stands behind the hall's plane inside its rectangle is cut from the
// hall's set: it neither blocks the exit nor the walk out of it.
TEST(LinkTraversalBulkPass, TheExitRoomCheckCountsOnlyWhatStandsInFrontOfTheExitPlane)
{
    const Vec3d exit(40.0f - ApertureTolerance::ExitSeparation, 1.0f, 0.0f);
    {
        DoorWorld fx(Around::OpenFloors);
        (void)AddStaticBox(fx.Physics, Vec3d(0.2f, 0.5f, 0.5f), Vec3d(40.25f, 1.0f, 0.0f));
        (void)fx.Sets.BuildPending();
        const EntityId probe = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
        const std::optional<StaticCollisionSource> hall = StaticCollisionAt(&fx.Movers, kDoor, DockSide::B);
        ASSERT_TRUE(hall.has_value());
        EXPECT_TRUE(CharacterHasRoomAt(fx.Physics, probe, CharacterController{}, Vec3d::Up(), exit, *hall));
        EXPECT_FALSE(CharacterHasRoomAt(fx.Physics, probe, CharacterController{}, Vec3d::Up(), exit, StaticCollisionSource{}))
            << "the level's geometry has the box there";

        fx.Movers.RecordSweeps(true);
        const EntityId walker = fx.Character(Vec3d{ 0.5f, 1.0f, -2 }, PersistentStoragePartition);
        fx.WalkForward(walker, 120);
        EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
        EXPECT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear);
    }
    {
        DoorWorld fx(Around::OpenFloors);
        (void)AddStaticBox(fx.Physics, Vec3d(0.2f, 0.5f, 0.5f), Vec3d(39.7f, 1.0f, 0.0f));
        (void)fx.Sets.BuildPending();
        const EntityId probe = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
        const std::optional<StaticCollisionSource> hall = StaticCollisionAt(&fx.Movers, kDoor, DockSide::B);
        ASSERT_TRUE(hall.has_value());
        EXPECT_FALSE(CharacterHasRoomAt(fx.Physics, probe, CharacterController{}, Vec3d::Up(), exit, *hall));
    }
}

// A post a stride past the exit leaves room for a body that stands and none for one lying along the way out.
TEST(LinkTraversalBulkPass, TheExitNeedsRoomForTheCapsuleAlongItsOwnUp)
{
    for (const bool onAWall : { false, true })
    {
        DoorWorld fx(Around::Open);
        (void)AddStaticBox(fx.Physics, Vec3d(0.1f, 2.0f, 2.0f), Vec3d(39.2f, 1.0f, 0.0f));
        (void)fx.Sets.BuildPending();
        fx.Movers.RecordSweeps(true);
        World& world = fx.Runtime.Entities();
        const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -1.0f }, PersistentStoragePartition);
        const Quatf stands = onAWall ? Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f)) : Quatf::Identity();
        ASSERT_TRUE(SetGravityFrame(world, walker, stands, { "test" }));
        for (int tick = 0; tick < 60 && RelocationSerialOf(world, walker) == 0; ++tick)
            fx.Tick(walker, Vec3d(0.0f, 0.0f, 3.0f));
        EXPECT_EQ(RelocationSerialOf(world, walker), onAWall ? 0u : 1u) << "standing on a wall: " << onAWall;
        EXPECT_EQ(world.TryGet<LinkCrossing>(walker)->Refusal,
                  onAWall ? CrossingRefusal::ExitBlocked : CrossingRefusal::None);
    }
}

// Through the room's door and, still straddling the hall's, straight back.
TEST(LinkTraversalBulkPass, TurningBackWhileStraddlingTheExitCrossesBack)
{
    DoorWorld fx(Around::FlushWalls);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    for (int tick = 0; tick < 120 && RelocationSerialOf(fx.Runtime.Entities(), walker) == 0; ++tick)
        fx.WalkForward(walker, 1);
    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
    ASSERT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Committed);

    const auto walkBack = [&] { fx.Tick(walker, fx.Carried(walker, Vec3d(0.0f, -2.0f, -3.0f))); };
    for (int tick = 0; tick < 60 && RelocationSerialOf(fx.Runtime.Entities(), walker) == 1; ++tick)
        walkBack();
    ASSERT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 2u);
    for (int tick = 0; tick < 30; ++tick)
        walkBack();
    EXPECT_LT(fx.Centre(walker).Z, -1.0f) << "walked back out into the room";
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::Stable);
    EXPECT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear);
}

// An opening exactly the aperture's size, its sides and top flush with the
// rectangle's edges, running a recess 1.5 m back to a wall.
TEST(LinkTraversalBulkPass, ARecessBehindTheApertureIsStillCrossed)
{
    for (const float offset : { 0.0f, 0.6f, -0.6f })
    {
        DoorWorld fx(Around::OpenFloors);
        (void)AddStaticBox(fx.Physics, Vec3d(0.25f, 2.0f, 0.75f), Vec3d(-1.25f, 1.0f, 0.75f));
        (void)AddStaticBox(fx.Physics, Vec3d(0.25f, 2.0f, 0.75f), Vec3d(1.25f, 1.0f, 0.75f));
        (void)AddStaticBox(fx.Physics, Vec3d(1.0f, 0.25f, 0.75f), Vec3d(0.0f, 3.25f, 0.75f));
        (void)AddStaticBox(fx.Physics, Vec3d(1.5f, 2.0f, 0.1f), Vec3d(0.0f, 1.0f, 1.6f));
        fx.Movers.RecordSweeps(true);
        const EntityId walker = fx.Character(Vec3d{ offset, 1.0f, -2 }, PersistentStoragePartition);
        fx.WalkForward(walker, 120);
        EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u) << offset;
        EXPECT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Clear) << offset;
    }
}

// Several characters through the door at once, each at its own offset and pace: the order Drive meets them in changes no
// position. They pass through each other: of two who meet, the first to move has the spot.
TEST(LinkTraversalBulkPass, SeveralStraddlersEndWhereTheyWouldInAnyDriveOrder)
{
    const std::vector<Vec3d> starts{ { -0.6f, 1.0f, -2.0f }, { 0.0f, 1.0f, -1.2f }, { 0.4f, 1.0f, -2.6f },
                                     { 1.5f, 1.0f, -1.5f } };
    const auto walk = [&](bool reversed) {
        DoorWorld fx(Around::FlushWalls);
        fx.Movers.RecordSweeps(true);
        std::vector<EntityId> walkers(starts.size());
        for (std::size_t made = 0; made < starts.size(); ++made)
        {
            const std::size_t index = reversed ? starts.size() - 1 - made : made;
            walkers[index] = fx.Character(starts[index], PersistentStoragePartition);
        }
        World& world = fx.Runtime.Entities();
        fx.Movers.Reconcile(world, fx.Partitions);
        for (const EntityId a : walkers)
            for (const EntityId b : walkers)
                fx.Physics.ExcludePair(fx.Movers.BodyOf(world, a), fx.Movers.BodyOf(world, b));
        std::vector<std::vector<Vec3d>> paths(starts.size());
        for (int tick = 0; tick < 150; ++tick)
        {
            fx.Tick(walkers, [&](EntityId walker) {
                const float x = walker == walkers.back() ? -0.8f : 0.0f;
                return fx.Carried(walker, Vec3d(x, -2.0f, 3.0f));
            });
            for (std::size_t index = 0; index < walkers.size(); ++index)
                paths[index].push_back(fx.Centre(walkers[index]));
        }
        for (const EntityId walker : walkers)
            EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
        return paths;
    };
    const std::vector<std::vector<Vec3d>> inOrder = walk(false);
    const std::vector<std::vector<Vec3d>> reversed = walk(true);
    for (std::size_t index = 0; index < inOrder.size(); ++index)
        for (std::size_t tick = 0; tick < inOrder[index].size(); ++tick)
            ASSERT_EQ(inOrder[index][tick], reversed[index][tick]) << "walker " << index << " tick " << tick;
}

TEST(LinkTraversalBulkPass, TheBulkPassAndTheSharedStepCrossOnTheSameTickAtTheSamePlace)
{
    // The step a replay runs and the live bulk pass, given the same request every tick.
    DoorWorld stepped(Around::OpenFloors);
    DoorWorld bulk(Around::OpenFloors);
    bulk.Movers.RecordSweeps(true);
    const EntityId replayed = stepped.Character(Vec3d{ 0.1f, 1.0f, -2 }, PersistentStoragePartition);
    const EntityId live = bulk.Character(Vec3d{ 0.1f, 1.0f, -2 }, PersistentStoragePartition);
    MovementIntent intent;
    intent.WishDir = Vec3d{ 0, 0, 1 };
    int steppedTick = -1;
    int bulkTick = -1;
    for (int tick = 0; tick < 240; ++tick)
    {
        StepBothWays(stepped, replayed, bulk, live, intent, static_cast<std::uint64_t>(tick));
        if (steppedTick < 0 && RelocationSerialOf(stepped.Runtime.Entities(), replayed) == 1u)
            steppedTick = tick;
        if (bulkTick < 0 && RelocationSerialOf(bulk.Runtime.Entities(), live) == 1u)
            bulkTick = tick;
        ASSERT_LT((stepped.Centre(replayed) - bulk.Centre(live)).Magnitude(), 1e-4f) << "tick " << tick;
    }
    ASSERT_GE(steppedTick, 0) << "the walk reached the door";
    EXPECT_EQ(steppedTick, bulkTick);
}

// The level's wall fills the opening; what the body meets there is the local set, with the wall cut out of it.
TEST(LinkTraversalBulkPass, ACrouchedCharacterStandsUpInAnOpening)
{
    DoorWorld fx(Around::FlushWalls);
    fx.Movers.RecordSweeps(true);
    World& world = fx.Runtime.Entities();
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -1 }, PersistentStoragePartition);
    world.AddComponent<CharacterCrouch>(walker, CharacterCrouch{});
    const auto height = [&] { return std::as_const(world).TryGet<CharacterController>(walker)->Height; };
    const auto tick = [&](bool down, float ahead) {
        StepCrouch(world, &fx.Movers, walker, down, kDt);
        fx.Tick(walker, Vec3d(0.0f, -2.0f, ahead));
    };
    for (int i = 0; i < 20; ++i)
        tick(true, 0.0f);
    ASSERT_FLOAT_EQ(height(), 1.2f);
    for (int i = 0; i < 120 && fx.Centre(walker).Z < -0.1f; ++i)
        tick(true, 1.0f);
    ASSERT_EQ(RelocationSerialOf(world, walker), 0u);
    ASSERT_LT(fx.Centre(walker).Z, 0.0f) << "it stands across the plane, not past it";

    const float soles = fx.Centre(walker).Y - 0.6f;
    for (int i = 0; i < 20; ++i)
        tick(false, 0.0f);
    EXPECT_FLOAT_EQ(height(), 1.8f);
    EXPECT_NEAR(fx.Centre(walker).Y - 0.9f, soles, 0.01f);
}
