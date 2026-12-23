// Apertures lying flat in a floor and a ceiling: a character stands on the rim,
// drops through the opening and comes out of the ceiling (docs/zone/links.md,
// "Openings in a floor").

#include "LinkCrossingHost.h"

#include <movement/CharacterRoom.h>
#include <movement/CharacterTickStep.h>
#include <movement/LinkCrossingLog.h>
#include <movement/LinkTraversal.h>
#include <movement/MovementIntent.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/MotionChannels.h>
#include <physics/CharacterReach.h>
#include <world/relocation/RelocationSerial.h>
#include <zone/CrossesZones.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <utility>
#include <vector>

using namespace LinkCrossingTest;

namespace
{
    constexpr float kCeiling = 6.0f;
    // A default character's centre standing on the floor at zero.
    constexpr float kStanding = 0.9f;
    constexpr float kGravity = 9.81f;

    EntityBuildPackage ApertureLying(PersistentEntityId id, const Vec3d& position, float pitchDegrees,
                                     const Vec2d& mouth)
    {
        return ApertureFacing(id, position, Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(pitchDegrees)), mouth);
    }

    // The room's aperture lies in its floor at the origin, facing up; the hall's in its
    // ceiling at x = 40, six metres over the hall's floor, facing down. Both slabs are whole.
    struct FloorWorld : LinkCrossingHost
    {
        explicit FloorWorld(const Vec2d& mouth = { 1.0f, 1.0f }, std::uint32_t directions = DockDirectionBoth,
                            bool hallArrived = true, bool roomFloor = true)
            : Mouth(mouth)
        {
            if (roomFloor)
                (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(0.0f, -0.25f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(40.0f, -0.25f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(40.0f, kCeiling + 0.25f, 0.0f));
            Import(kRoom, ApertureLying(kRoomAperture, Vec3d::Zero(), 90.0f, mouth));
            if (hallArrived)
                ImportHall();
            WorldLink link = LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture);
            link.Directions = directions;
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link));
            ImportLinks(links);
            Movers.RecordSweeps(true);
        }

        void ImportHall()
        {
            Import(kHall, ApertureLying(kHallAperture, Vec3d{ 40.0f, kCeiling, 0.0f }, -90.0f, Mouth));
        }

        EntityId Standing(float x, float z = 0.0f)
        {
            return Character(Vec3d{ x, kStanding + 0.02f, z }, PersistentStoragePartition);
        }

        std::uint64_t Crossings(EntityId character) { return RelocationSerialOf(Runtime.Entities(), character); }

        SupportKind Support(EntityId character)
        {
            return std::as_const(Runtime.Entities()).TryGet<SupportState>(character)->Kind;
        }

        // One tick of walking under gravity, as locomotion would ask for it.
        void Walk(EntityId character, const Vec3d& across)
        {
            const World& world = Runtime.Entities();
            const KinematicState* motion = world.TryGet<KinematicState>(character);
            const bool supported = motion == nullptr || Support(character) == SupportKind::Stable;
            const float down = supported ? -kGravity * kDt : motion->Velocity.Y - kGravity * kDt;
            Tick(character, Vec3d(across.X, down, across.Z));
        }

        void Walk(EntityId character, const Vec3d& across, int ticks)
        {
            for (int tick = 0; tick < ticks; ++tick)
                Walk(character, across);
        }

        // Standing on the room's floor, all of it in front of the opening's plane.
        void ExpectStandingInTheRoom(EntityId character, const std::string& what)
        {
            EXPECT_EQ(Crossings(character), 0u) << what;
            EXPECT_NEAR(Centre(character).Y, kStanding, 0.03f) << what;
            EXPECT_EQ(Support(character), SupportKind::Stable) << what;
        }

        LinkTraversalStats& Stats() { return EnsureLinkCrossings(Runtime.Entities()).Stats; }

        Vec2d Mouth;
    };
}

TEST(FloorOpening, ACharacterStandingOverTheOpeningDropsThroughAndComesOutOfTheCeiling)
{
    FloorWorld fx;
    const EntityId walker = fx.Standing(0.0f);
    for (int tick = 0; tick < 60 && fx.Crossings(walker) == 0; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -4.0f, 0.0f));

    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 0u) << "the uncut floor was met instead of the opening";
    ASSERT_EQ(fx.Crossings(walker), 1u) << "stopped at height " << fx.Centre(walker).Y;
    EXPECT_NEAR(fx.Centre(walker).X, 40.0f, 0.05f);
    EXPECT_LT(fx.Centre(walker).Y, kCeiling);

    fx.Walk(walker, Vec3d::Zero(), 120);
    EXPECT_NEAR(fx.Centre(walker).Y, kStanding, 0.03f) << "on the hall's floor";
    EXPECT_EQ(fx.Support(walker), SupportKind::Stable);
}

// Every height a tick at the default speed limit can begin at and still touch the opening.
TEST(FloorOpening, AtTheSpeedLimitTheOpeningIsStillWithinReach)
{
    FloorWorld fx;
    const EntityId walker = fx.Standing(0.0f);
    const float tick = kDefaultCharacterSpeedLimit * kDt;
    for (float height = kStanding; height < kStanding + tick + 0.1f; height += 0.04f)
        for (const Vec3d& heading : { Vec3d(0.0f, -1.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.7071f, -0.7071f, 0.0f),
                                      Vec3d(0.0f, -0.7071f, -0.7071f) })
        {
            (void)PlaceCharacterCentre(fx.Runtime.Entities(), &fx.Movers, walker, Vec3d{ 0.0f, height, 0.0f },
                                       CharacterPlacement::Snapped);
            *fx.Runtime.Entities().TryGet<LinkCrossing>(walker) = LinkCrossing{};
            fx.Tick(walker, heading * kDefaultCharacterSpeedLimit);
            ASSERT_EQ(fx.Sets.Stats().BeyondReach, 0u)
                << "from " << height << " heading (" << heading.X << ", " << heading.Y << ", " << heading.Z << ")";
        }
}

TEST(FloorOpening, PastTheSpeedLimitTheUncutFloorStopsItAndIsCounted)
{
    FloorWorld fx;
    const EntityId walker = fx.Character(Vec3d{ 0.0f, kStanding + 1.0f, 0.0f }, PersistentStoragePartition);
    fx.Tick(walker, Vec3d(0.0f, -(kDefaultCharacterSpeedLimit * 2.0f), 0.0f));
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 1u);
    EXPECT_EQ(fx.Crossings(walker), 0u);
    EXPECT_GT(fx.Centre(walker).Y, 0.85f);

    fx.Walk(walker, Vec3d::Zero(), 60);
    EXPECT_EQ(fx.Crossings(walker), 1u) << "and the next tick at an ordinary speed meets the opening";
}

TEST(FloorOpening, TheRimHoldsACharacterUpStandingAndWalkingAlongIt)
{
    FloorWorld fx;
    // Centre over the floor, capsule reaching out over the opening.
    const EntityId walker = fx.Standing(1.12f, -0.8f);
    fx.Walk(walker, Vec3d::Zero(), 30);
    fx.ExpectStandingInTheRoom(walker, "still");
    for (int tick = 0; tick < 60; ++tick)
    {
        fx.Walk(walker, Vec3d(0.0f, 0.0f, 1.6f));
        fx.ExpectStandingInTheRoom(walker, std::format("walking, tick {}", tick));
    }
    EXPECT_NEAR(fx.Centre(walker).X, 1.12f, 0.02f);
    EXPECT_GT(fx.Centre(walker).Z, 0.7f);
}

// From every side and across the width, at a walk: over the rim, in, and out of the ceiling.
TEST(FloorOpening, WalkingInFromAnySideFallsThrough)
{
    for (const float speed : { 1.0f, 3.0f, 5.0f })
        for (const float lateral : { 0.0f, 0.4f, -0.65f })
            for (const bool alongX : { true, false })
                for (const float from : { -2.0f, 2.0f })
                {
                    FloorWorld fx;
                    const EntityId walker = alongX ? fx.Standing(from, lateral) : fx.Standing(lateral, from);
                    const float ahead = from < 0.0f ? speed : -speed;
                    const Vec3d across = alongX ? Vec3d(ahead, 0.0f, 0.0f) : Vec3d(0.0f, 0.0f, ahead);
                    for (int tick = 0; tick < 240 && fx.Crossings(walker) == 0; ++tick)
                        fx.Walk(walker, across);
                    const std::string what = std::format("{} m/s, {} off centre, from {} along {}", speed, lateral, from,
                                                         alongX ? "x" : "z");
                    const Vec3d end = fx.Centre(walker);
                    EXPECT_EQ(fx.Crossings(walker), 1u)
                        << what << " ended at (" << end.X << ", " << end.Y << ", " << end.Z << ")";
                    fx.Walk(walker, Vec3d::Zero(), 120);
                    EXPECT_NEAR(fx.Centre(walker).Y, kStanding, 0.03f) << what << ", on the hall's floor";
                }
}

// Pushed against one side of the opening the whole way, going in and coming out: no edge of either slab holds it.
TEST(FloorOpening, PushingAgainstItsSideTheWholeWayThroughDoesNotHangThere)
{
    for (const float speed : { 1.0f, 3.0f, 5.0f })
        for (const Vec3d& towards : { Vec3d(1, 0, 0), Vec3d(-1, 0, 0), Vec3d(0, 0, 1), Vec3d(0, 0, -1),
                                      Vec3d(0.7071f, 0, 0.7071f) })
            for (const bool turnsRound : { false, true })
            {
                FloorWorld fx;
                const EntityId walker = fx.Standing(towards.X * -0.6f, towards.Z * -0.6f);
                int ticks = 0;
                while (ticks < 90 && fx.Centre(walker).X < 20.0f)
                {
                    fx.Walk(walker, towards * speed);
                    ++ticks;
                }
                const std::string what = std::format("{} m/s towards ({}, {}){}", speed, towards.X, towards.Z,
                                                     turnsRound ? ", then back" : "");
                ASSERT_LT(ticks, 90) << what << ": held in the room's floor at height " << fx.Centre(walker).Y;
                while (ticks < 240 && fx.Centre(walker).Y > 1.0f)
                {
                    fx.Walk(walker, towards * (turnsRound ? -speed : speed));
                    ++ticks;
                }
                EXPECT_LT(ticks, 200) << what << ": held in the hall's ceiling at height " << fx.Centre(walker).Y;
            }
}

// Falling onto the edge of the opening at every offset: through it, or standing on its rim, never in between.
TEST(FloorOpening, FallingOntoTheEdgeEndsThroughItOrOnTheRim)
{
    for (float lateral = 0.5f; lateral < 1.4f; lateral += 0.03f)
        for (const float speed : { 2.0f, 12.0f, 49.0f })
        {
            FloorWorld fx;
            const EntityId walker = fx.Character(Vec3d{ lateral, 2.5f, 0.1f }, PersistentStoragePartition);
            fx.Tick(walker, Vec3d(0.0f, -speed, 0.0f));
            int behind = 0;
            for (int tick = 0; tick < 120; ++tick)
            {
                fx.Walk(walker, Vec3d::Zero());
                behind += fx.Crossings(walker) == 0 && fx.Centre(walker).Y < 0.0f ? 1 : 0;
            }
            const std::string what = std::format("{} off centre at {} m/s", lateral, speed);
            EXPECT_EQ(behind, 0) << what << ": left behind the plane";
            EXPECT_NEAR(fx.Centre(walker).Y, kStanding, 0.03f) << what;
            EXPECT_EQ(fx.Support(walker), SupportKind::Stable) << what;
        }
}

// An opening the capsule does not fit: walked over, and never sunk into.
TEST(FloorOpening, AnOpeningTooSmallForTheCapsuleIsWalkedOver)
{
    for (const float half : { 0.1f, 0.2f, 0.3f, 0.315f })
    {
        FloorWorld fx(Vec2d{ half, half });
        const EntityId walker = fx.Standing(-1.5f);
        float lowest = kStanding;
        for (int tick = 0; tick < 120; ++tick)
        {
            fx.Walk(walker, Vec3d(2.0f, 0.0f, 0.0f));
            lowest = std::min(lowest, fx.Centre(walker).Y);
        }
        EXPECT_EQ(fx.Crossings(walker), 0u) << "half " << half;
        EXPECT_GT(lowest, 0.55f) << "half " << half << " sank into it";
        EXPECT_GT(fx.Centre(walker).X, half + 0.4f) << "half " << half << " was caught by it";

        const EntityId standing = fx.Standing(0.0f);
        for (int tick = 0; tick < 120; ++tick)
            fx.Walk(standing, Vec3d::Zero());
        EXPECT_GT(fx.Centre(standing).Y, 0.55f) << "half " << half;
        EXPECT_EQ(fx.Crossings(standing), 0u) << "half " << half;
    }
}

TEST(FloorOpening, AnEndThatLetsNobodyInIsSolidFloor)
{
    FloorWorld fx({ 1.0f, 1.0f }, DockDirectionBToA);
    const EntityId still = fx.Standing(0.0f);
    fx.Walk(still, Vec3d::Zero(), 60);
    fx.ExpectStandingInTheRoom(still, "still");
    EXPECT_NEAR(fx.Centre(still).X, 0.0f, 1e-3f) << "the floor holds it where it stands";

    const EntityId walker = fx.Standing(-2.0f, 0.3f);
    fx.Walk(walker, Vec3d::Zero(), 10);
    for (int tick = 0; tick < 120; ++tick)
    {
        fx.Walk(walker, Vec3d(2.0f, 0.0f, 0.0f));
        fx.ExpectStandingInTheRoom(walker, std::format("tick {}", tick));
    }
    EXPECT_GT(fx.Centre(walker).X, 1.5f);
    EXPECT_EQ(fx.Stats().PutOnRim, 0u);
}

TEST(FloorOpening, ACharacterBoundToItsZoneStandsOnTheOpeningOthersFallThrough)
{
    FloorWorld fx;
    const EntityId bound = fx.Character(Vec3d{ 0.0f, kStanding, 0.0f }, fx.PartitionOf(kRoom));
    for (int tick = 0; tick < 60; ++tick)
        fx.Walk(bound, Vec3d::Zero());
    fx.ExpectStandingInTheRoom(bound, "bound to its zone");

    const EntityId free = fx.Standing(0.0f, 0.1f);
    for (int tick = 0; tick < 60; ++tick)
        fx.Walk(free, Vec3d::Zero());
    EXPECT_EQ(fx.Crossings(free), 1u);
}

TEST(FloorOpening, AnOpeningWhoseFarZoneHasNotArrivedIsFloorUntilItDoes)
{
    FloorWorld fx({ 1.0f, 1.0f }, DockDirectionBoth, false);
    const EntityId walker = fx.Standing(0.2f);
    fx.Walk(walker, Vec3d::Zero(), 60);
    fx.ExpectStandingInTheRoom(walker, "the hall is not there yet");

    fx.ImportHall();
    fx.Resolve();
    fx.Walk(walker, Vec3d::Zero(), 60);
    EXPECT_EQ(fx.Crossings(walker), 1u);
}

// What only the authority knows does not close the floor, or a client would fall in
// where the authority stands; the traveller ends on the rim instead.
TEST(FloorOpening, ARefusalOnlyTheAuthorityKnowsPutsItOnTheRim)
{
    FloorWorld fx;
    ZoneParticipation asleep = kPlayed;
    asleep.Logic = false;
    fx.SetParticipation(kHall, asleep);
    const EntityId visitor = fx.Character(Vec3d{ 0.0f, kStanding, 0.0f }, fx.PartitionOf(kRoom));
    fx.Runtime.Entities().AddComponent<CrossesZones>(visitor);
    EXPECT_FALSE(ApertureClosedTo(fx.Runtime.Entities(), visitor, { kDoor, DockSide::A }));
    for (int tick = 0; tick < 120; ++tick)
        fx.Walk(visitor, Vec3d::Zero());
    EXPECT_GT(fx.Stats().Refusals[static_cast<std::size_t>(CrossingRefusal::DestinationNoLogic)], 0u);
    EXPECT_GE(fx.Stats().PutOnRim, 1u);
    fx.ExpectStandingInTheRoom(visitor, "on the rim");
    EXPECT_GT(std::max(std::abs(fx.Centre(visitor).X), std::abs(fx.Centre(visitor).Z)), 1.0f);
}

// A moving box hangs where the ceiling lets out. The character is put back on the rim, standing.
TEST(FloorOpening, ABlockedFarSidePutsItBackOnTheRimStanding)
{
    for (const float lateral : { 0.0f, 0.3f, -0.5f })
    {
        FloorWorld fx;
        const PhysicsBodyId box =
            AddMovingBox(fx.Physics, Vec3d(1.5f, 0.2f, 1.5f), Vec3d(40.0f, kCeiling - 0.4f, 0.0f));
        const EntityId walker = fx.Standing(lateral);
        for (int tick = 0; tick < 60; ++tick)
        {
            fx.Walk(walker, Vec3d::Zero());
            ASSERT_GE(fx.Centre(walker).Y, 0.0f) << "tick " << tick;
        }
        fx.ExpectStandingInTheRoom(walker, std::format("lateral {}", lateral));
        EXPECT_EQ(fx.Stats().PutOnRim, 1u) << "once, not bouncing";
        EXPECT_GT(std::max(std::abs(fx.Centre(walker).X), std::abs(fx.Centre(walker).Z)), 1.0f);

        fx.Physics.RemoveBody(box);
        const Vec3d centre = fx.Centre(walker);
        fx.Walk(walker, Vec3d(-centre.X, 0.0f, -centre.Z) * 2.0f, 60);
        EXPECT_EQ(fx.Crossings(walker), 1u) << "and walking back in crosses once the way is clear";
    }
}

// The nearest side is behind a railing the capsule cannot pass: it is not put through it.
TEST(FloorOpening, TheRimBehindARailingIsNotChosen)
{
    FloorWorld fx;
    (void)AddStaticBox(fx.Physics, Vec3d(0.05f, 0.5f, 4.0f), Vec3d(1.1f, 0.5f, 0.0f));
    (void)AddMovingBox(fx.Physics, Vec3d(1.5f, 0.2f, 1.5f), Vec3d(40.0f, kCeiling - 0.4f, 0.0f));
    const EntityId walker = fx.Standing(0.4f);
    fx.Walk(walker, Vec3d::Zero(), 90);
    fx.ExpectStandingInTheRoom(walker, "on an open side");
    EXPECT_LT(fx.Centre(walker).X, 1.05f);
}

TEST(FloorOpening, RisingThroughTheCeilingComesOutOfTheFloorAndFallsBack)
{
    FloorWorld fx;
    const EntityId jumper = fx.Character(Vec3d{ 40.0f, 4.5f, 0.0f }, PersistentStoragePartition);
    fx.Tick(jumper, Vec3d(0.0f, 8.0f, 0.0f));
    float highest = -1.0f;
    for (int tick = 0; tick < 180; ++tick)
    {
        fx.Walk(jumper, Vec3d::Zero());
        if (fx.Crossings(jumper) == 1u)
            highest = std::max(highest, fx.Centre(jumper).Y);
    }
    EXPECT_EQ(fx.Crossings(jumper), 2u);
    EXPECT_GT(highest, 0.5f) << "out of the floor";
    EXPECT_NEAR(fx.Centre(jumper).X, 40.0f, 0.1f);
    EXPECT_NEAR(fx.Centre(jumper).Y, kStanding, 0.03f) << "back on the hall's floor";
}

// Out of a floor that lets nothing back in: it lands beside the opening it came out of.
TEST(FloorOpening, RisingOutOfAOneWayFloorLandsOnItsRim)
{
    FloorWorld fx({ 1.0f, 1.0f }, DockDirectionBToA);
    const EntityId jumper = fx.Character(Vec3d{ 40.0f, 4.5f, 0.0f }, PersistentStoragePartition);
    fx.Tick(jumper, Vec3d(0.0f, 8.0f, 0.0f));
    for (int tick = 0; tick < 180; ++tick)
        fx.Walk(jumper, Vec3d::Zero());
    EXPECT_EQ(fx.Crossings(jumper), 1u);
    EXPECT_LT(std::abs(fx.Centre(jumper).X), 2.0f) << "in the room";
    EXPECT_NEAR(fx.Centre(jumper).Y, kStanding, 0.03f);
    EXPECT_EQ(fx.Support(jumper), SupportKind::Stable);
}

TEST(FloorOpening, ALinkRemovedUnderACharacterWaistDeepLeavesItOnTheFloor)
{
    FloorWorld fx;
    fx.PreSimulate();
    const EntityId walker = fx.Standing(0.2f);
    for (int tick = 0; tick < 60 && fx.Centre(walker).Y > 0.3f; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    ASSERT_LT(fx.Centre(walker).Y, 0.31f);
    ASSERT_EQ(fx.Crossings(walker), 0u);

    fx.DestroyLinks();
    fx.PreSimulate();
    fx.Traversal.ResolveVanishedLinks();
    EXPECT_TRUE(CharacterHasRoomAt(fx.Physics, walker, CharacterController{}, Vec3d::Up(), fx.Centre(walker),
                                   StaticCollisionSource{}));
    fx.Walk(walker, Vec3d::Zero(), 30);
    fx.ExpectStandingInTheRoom(walker, "the floor closed");
}

// A capsule larger than the default one asks its link for more reach, and only that link grows.
TEST(FloorOpening, ACapsuleLargerThanTheDefaultAsksForTheReachItNeeds)
{
    FloorWorld fx({ 1.5f, 1.5f });
    CharacterController tall;
    tall.Height = 3.4f;
    tall.Radius = 0.6f;
    const EntityId giant = fx.Standing(0.0f);
    World& world = fx.Runtime.Entities();
    *world.TryGet<CharacterController>(giant) = tall;
    (void)PlaceCharacterCentre(world, nullptr, giant, Vec3d{ 0.0f, 1.72f, 0.0f }, CharacterPlacement::Snapped);
    fx.Tick(giant, Vec3d(0.0f, -1.0f, 0.0f));
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 1u) << "the default reach is too short for it";

    fx.Walk(giant, Vec3d::Zero(), 120);
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 1u) << "once the sets are built again they reach it";
    EXPECT_EQ(fx.Crossings(giant), 1u);
}

TEST(FloorOpening, TheBulkPassAndTheSharedStepFallThroughOnTheSameTickAtTheSamePlace)
{
    for (const bool blocked : { false, true })
    {
        FloorWorld stepped;
        FloorWorld bulk;
        if (blocked)
            for (FloorWorld* fx : { &stepped, &bulk })
                (void)AddMovingBox(fx->Physics, Vec3d(1.5f, 0.2f, 1.5f), Vec3d(40.0f, kCeiling - 0.4f, 0.0f));
        stepped.Movers.RecordSweeps(false);
        const EntityId replayed = stepped.Standing(-1.6f, 0.1f);
        const EntityId live = bulk.Standing(-1.6f, 0.1f);
        MovementIntent intent;
        intent.WishDir = Vec3d{ 1, 0, 0 };
        for (int tick = 0; tick < 180; ++tick)
        {
            StepBothWays(stepped, replayed, bulk, live, intent, static_cast<std::uint64_t>(tick));
            ASSERT_LT((stepped.Centre(replayed) - bulk.Centre(live)).Magnitude(), 1e-4f)
                << "tick " << tick << (blocked ? " blocked" : "");
            ASSERT_EQ(stepped.Crossings(replayed), bulk.Crossings(live)) << "tick " << tick;
        }
        EXPECT_EQ(stepped.Crossings(replayed), blocked ? 0u : 1u);
    }
}

namespace
{
    // The opening fills the floor of a shaft four metres high, and the far side is blocked: no side of
    // the rim has room for a capsule, so a character kept from crossing is held at the plane.
    struct ShaftWorld : FloorWorld
    {
        ShaftWorld()
        {
            (void)AddStaticBox(Physics, Vec3d(0.05f, 2.0f, 1.1f), Vec3d(1.05f, 2.0f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(0.05f, 2.0f, 1.1f), Vec3d(-1.05f, 2.0f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(1.1f, 2.0f, 0.05f), Vec3d(0.0f, 2.0f, 1.05f));
            (void)AddStaticBox(Physics, Vec3d(1.1f, 2.0f, 0.05f), Vec3d(0.0f, 2.0f, -1.05f));
            (void)AddMovingBox(Physics, Vec3d(1.5f, 0.2f, 1.5f), Vec3d(40.0f, kCeiling - 0.4f, 0.0f));
        }

        std::size_t Logged() { return Lines.Warnings().size() + Lines.Errors().size(); }

        std::uint64_t Refused() { return Stats().Refusals[static_cast<std::size_t>(CrossingRefusal::ExitBlocked)]; }
    };
}

// With nowhere on the rim to stand, the character is held at the plane, waist deep: it neither crosses nor sinks
// further, nothing grows with the ticks, and a jump or a push against the shaft's wall ends the same way.
TEST(FloorOpening, WithNoSideOfTheRimToStandOnTheCharacterIsHeldAtThePlane)
{
    ShaftWorld fx;
    const EntityId walker = fx.Standing(0.0f);
    constexpr int settle = 60;
    constexpr int ticks = 400;
    float lowest = kStanding;
    float highest = 0.0f;
    float largestStep = 0.0f;
    std::size_t loggedAfterSettling = 0;
    std::uint64_t builds = 0;
    for (int tick = 0; tick < ticks; ++tick)
    {
        const float before = fx.Centre(walker).Y;
        fx.Walk(walker, Vec3d::Zero());
        if (tick == settle)
        {
            loggedAfterSettling = fx.Logged();
            builds = fx.Sets.Stats().Builds;
        }
        if (tick > settle)
        {
            lowest = std::min(lowest, fx.Centre(walker).Y);
            highest = std::max(highest, fx.Centre(walker).Y);
            largestStep = std::max(largestStep, std::abs(fx.Centre(walker).Y - before));
        }
        ASSERT_EQ(fx.Crossings(walker), 0u) << "tick " << tick;
    }
    EXPECT_GE(lowest, -1.0e-3f) << "sank past the plane";
    EXPECT_LE(highest, 1.0e-2f) << "rose off it";
    EXPECT_LT(largestStep, 0.01f) << "jitter in a tick";
    EXPECT_EQ(fx.Stats().PutOnRim, 0u);
    EXPECT_EQ(fx.Logged(), loggedAfterSettling) << "logging grew with the ticks";
    EXPECT_EQ(fx.Sets.Stats().Builds, builds) << "rebuilt on its own";
    EXPECT_LE(fx.Refused(), static_cast<std::uint64_t>(ticks)) << "no more than one refusal a tick";
    EXPECT_GT(fx.Refused(), 0u);
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 0u);
    const KinematicState* motion = std::as_const(fx.Runtime.Entities()).TryGet<KinematicState>(walker);
    ASSERT_NE(motion, nullptr);
    EXPECT_LT(std::abs(motion->Velocity.Y), 1.0f) << "gravity did not pile up";

    float peak = 0.0f;
    fx.Tick(walker, Vec3d(0.0f, 5.0f, 0.0f));
    for (int tick = 0; tick < 120; ++tick)
    {
        fx.Walk(walker, Vec3d::Zero());
        peak = std::max(peak, fx.Centre(walker).Y);
        ASSERT_GE(fx.Centre(walker).Y, -1.0e-3f) << "jump, tick " << tick;
    }
    EXPECT_GT(peak, 0.5f) << "the jump left the plane";
    EXPECT_LT(peak, 1.5f) << "and was no more than a jump";
    EXPECT_LT(fx.Centre(walker).Y, 1.0e-2f) << "back at the plane";
    EXPECT_EQ(fx.Crossings(walker), 0u);

    for (const Vec3d& towards : { Vec3d(4, 0, 0), Vec3d(-4, 0, 0), Vec3d(0, 0, 4), Vec3d(0, 0, -4), Vec3d(3, 0, 3) })
    {
        fx.Walk(walker, towards, 90);
        EXPECT_EQ(fx.Crossings(walker), 0u);
        EXPECT_GE(fx.Centre(walker).Y, -1.0e-3f);
        EXPECT_LT(fx.Centre(walker).Y, 1.0e-2f);
        EXPECT_LT(std::max(std::abs(fx.Centre(walker).X), std::abs(fx.Centre(walker).Z)), 1.0f)
            << "stays in the shaft";
    }
    EXPECT_EQ(fx.Stats().PutOnRim, 0u);
    EXPECT_EQ(fx.Logged(), loggedAfterSettling);
}

// With no rim, the far side's floor alone holds a capsule up at the edge of the opening,
// and its contact there still counts as ground.
TEST(FloorOpening, SupportOnTheFarSidesFloorCountsAtTheEdgeOfTheOpening)
{
    FloorWorld fx({ 1.0f, 1.0f }, DockDirectionBoth, true, false);
    (void)AddStaticBox(fx.Physics, Vec3d(1.0f, 0.1f, 1.0f), Vec3d(40.0f, kCeiling - 0.5f, 0.0f));
    const EntityId walker = fx.Character(Vec3d{ 0.99f, 2.5f, 0.0f }, PersistentStoragePartition);
    fx.Walk(walker, Vec3d::Zero(), 120);
    EXPECT_EQ(fx.Crossings(walker), 0u);
    EXPECT_NEAR(fx.Centre(walker).Y, 0.5f, 0.03f) << "on the ledge, 0.4 m under the plane";
    EXPECT_EQ(fx.Support(walker), SupportKind::Stable);
}

namespace
{
    constexpr float kLedge = 0.04f;
    constexpr float kStep = 0.3f;

    // Walks off a ledge a capsule's skin high, in 40 ticks. Ground snap puts it back on the floor; without it
    // nothing takes it down, since locomotion integrates gravity.
    float HeightAfterWalkingOffALedge(LinkCrossingHost& fx, const Vec3d& ledgeCentre, const Vec3d& heading)
    {
        (void)AddStaticBox(fx.Physics, Vec3d(0.4f, kLedge * 0.5f, 0.4f), ledgeCentre);
        const EntityId walker = fx.Character(
            Vec3d{ ledgeCentre.X, kStanding + kLedge, ledgeCentre.Z }, PersistentStoragePartition);
        for (int tick = 0; tick < 40; ++tick)
            fx.Tick(walker, heading * 1.5f);
        return fx.Centre(walker).Y;
    }

    // Walks into a step a little lower than the step height, at `heading`, for 35 ticks.
    Vec3d WalkIntoAStep(LinkCrossingHost& fx, const Vec3d& stepCentre, const Vec3d& stepHalf, const Vec3d& from,
                        const Vec3d& heading)
    {
        (void)AddStaticBox(fx.Physics, stepHalf, stepCentre);
        const EntityId walker = fx.Character(from, PersistentStoragePartition);
        for (int tick = 0; tick < 35; ++tick)
            fx.Tick(walker, heading * 2.0f);
        return fx.Centre(walker);
    }
}

TEST(FloorOpening, GroundSnapAndStairsAreOffNearTheOpeningAndOnAwayFromIt)
{
    const Vec3d along(0.0f, 0.0f, 1.0f);
    for (const float x : { 1.32f, -6.0f })
    {
        const bool near = x > 0.0f;
        FloorWorld ledge;
        const float height = HeightAfterWalkingOffALedge(ledge, Vec3d(x, kLedge * 0.5f, 0.0f), along);
        EXPECT_NEAR(height, near ? kStanding + kLedge : kStanding, 0.01f)
            << (near ? "left hovering by the opening" : "snapped to the floor");
        EXPECT_EQ(ledge.Sets.Stats().BeyondReach, 0u);

        FloorWorld stairs;
        const Vec3d end = WalkIntoAStep(stairs, Vec3d(x + 0.73f, kStep * 0.5f, 0.0f), Vec3d(0.95f, kStep * 0.5f, 0.5f),
                                        Vec3d(x, kStanding + 0.02f, -1.0f), along);
        if (near)
        {
            EXPECT_LT(end.Z, -0.7f) << "stopped by the step";
            EXPECT_NEAR(end.Y, kStanding, 0.03f);
        }
        else
        {
            EXPECT_GT(end.Z, -0.3f) << "went onto the step";
            EXPECT_NEAR(end.Y, kStanding + kStep, 0.03f);
        }
    }
}

// An upright doorway is no floor opening: the mover snaps to the ground and climbs stairs beside it.
TEST(FloorOpening, GroundSnapAndStairsStayOnNearAnUprightDoorway)
{
    const auto touchesTheDoor = [](DoorWorld& fx, const Vec3d& centre) {
        const LocalCollisionMotion motion{ .Centre = centre,
                                           .Swept = Aabb3d::FromCenterHalfExtent(centre, Vec3d(0.35f, 0.95f, 0.35f)),
                                           .Probed = Aabb3d::FromCenterHalfExtent(centre, Vec3d(0.6f, 1.2f, 0.6f)) };
        const LocalCollisionChoice choice = fx.Sets.Choose(std::nullopt, motion);
        return choice.At.has_value() && !choice.BeyondReach && choice.FloorOpening == nullptr;
    };
    {
        DoorWorld fx(Around::OpenFloors);
        (void)fx.Sets.BuildPending();
        EXPECT_TRUE(touchesTheDoor(fx, Vec3d(0.0f, kStanding, -0.3f))) << "the doorway's set is the one in use";
        EXPECT_NEAR(HeightAfterWalkingOffALedge(fx, Vec3d(0.0f, kLedge * 0.5f, -0.4f), Vec3d(1.0f, 0.0f, 0.0f)),
                    kStanding, 0.01f)
            << "snapped to the floor";
    }
    {
        DoorWorld fx(Around::OpenFloors);
        const Vec3d end = WalkIntoAStep(fx, Vec3d(1.2f, kStep * 0.5f, -0.425f), Vec3d(0.3f, kStep * 0.5f, 0.375f),
                                        Vec3d(0.0f, kStanding + 0.02f, -0.3f), Vec3d(1.0f, 0.0f, 0.0f));
        EXPECT_GT(end.X, 0.95f) << "went over the step";
        EXPECT_NEAR(end.Y, kStanding + kStep, 0.03f);
    }
}

namespace
{
    // An opening in a floor under one in the ceiling over it, which feeds it: a fall goes round, straight down
    // and unturned, so a stick held one way steers one way throughout.
    struct EndlessFall : LinkCrossingHost
    {
        static constexpr float kHalf = 0.9f;
        static constexpr float kAirSpeed = 2.5f;

        explicit EndlessFall(float height)
        {
            (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(0.0f, -0.25f, 0.0f));
            (void)AddStaticBox(Physics, Vec3d(8.0f, 0.25f, 8.0f), Vec3d(0.0f, height + 0.25f, 0.0f));
            const Vec2d mouth{ kHalf, kHalf };
            Import(kRoom, ApertureLying(kRoomAperture, Vec3d::Zero(), 90.0f, mouth));
            const Quatf facingDown = Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f))
                * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f));
            Import(kHall, ApertureFacing(kHallAperture, Vec3d{ 0.0f, height, 0.0f }, facingDown, mouth));
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(
                links.CreateEntity(), LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture)));
            ImportLinks(links);
            Movers.RecordSweeps(true);
            const ResolvedLink* door = Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor);
            EXPECT_TRUE(door != nullptr);
            if (door == nullptr)
                return;
            for (const Vec3d& axis : { Vec3d::Right(), Vec3d::Forward() })
                EXPECT_LT((door->AToB.Rotation.RotateVector(axis) - axis).Magnitude(), 1e-4f) << "unturned";
        }

        EntityId Falling(const Vec3d& centre, float speed)
        {
            const EntityId faller = Character(centre, PersistentStoragePartition);
            Runtime.Entities().TryGet<KinematicState>(faller)->Velocity = Vec3d(0.0f, -speed, 0.0f);
            return faller;
        }

        // As air control steers one that falls.
        void Fall(EntityId faller, const Vec3d& wishDir, int ticks, float maxFallSpeed)
        {
            World& world = Runtime.Entities();
            for (int tick = 0; tick < ticks; ++tick)
            {
                world.TryGet<MovementIntent>(faller)->WishDir = wishDir;
                const Vec3d velocity = std::as_const(world).TryGet<KinematicState>(faller)->Velocity;
                Tick(faller, Vec3d(wishDir.X * kAirSpeed, std::max(velocity.Y - kGravity * kDt, -maxFallSpeed),
                                  wishDir.Z * kAirSpeed));
            }
        }

        std::uint64_t Crossings(EntityId faller) { return RelocationSerialOf(Runtime.Entities(), faller); }
        std::uint64_t PutOnRim() { return EnsureLinkCrossings(Runtime.Entities()).Stats.PutOnRim; }

        bool StandsOnTheFloor(EntityId faller)
        {
            return std::as_const(Runtime.Entities()).TryGet<SupportState>(faller)->Kind == SupportKind::Stable
                && std::abs(Centre(faller).Y - kStanding) < 0.05f;
        }
    };

    const Vec3d kEast{ 1, 0, 0 };
}

TEST(EndlessFall, SteeringForTheEdgeStandsItThereAtAnySpeed)
{
    const float diagonal = std::sqrt(0.5f);
    for (const float height : { 2.5f, 4.5f, 5.0f })
        for (const float speed : { 10.0f, 20.0f, 35.0f, 50.0f })
            for (const Vec3d& steering : { kEast, Vec3d(-1, 0, 0), Vec3d(0, 0, 1), Vec3d(0, 0, -1),
                                      Vec3d(diagonal, 0, diagonal) })
            {
                SCOPED_TRACE(std::format("{} m high at {} m/s towards ({}, {})",
                                         height, speed, steering.X, steering.Z));
                EndlessFall fx(height);
                const EntityId faller = fx.Falling(Vec3d(0.0f, 1.2f, 0.0f), speed);
                fx.Fall(faller, Vec3d::Zero(), 30, speed);
                ASSERT_GT(fx.Crossings(faller), 0u);

                int ticks = 0;
                while (ticks < 90 && !fx.StandsOnTheFloor(faller))
                {
                    fx.Fall(faller, steering, 1, speed);
                    ++ticks;
                }
                EXPECT_LT(ticks, 90) << "still falling";
                EXPECT_GT(fx.Centre(faller).Dot(steering), EndlessFall::kHalf) << "on the side it steered for";
                fx.Fall(faller, Vec3d::Zero(), 30, speed);
                EXPECT_TRUE(fx.StandsOnTheFloor(faller)) << "and stays there";
                EXPECT_LE(fx.PutOnRim(), 1u);
            }
}

TEST(EndlessFall, WhoDoesNotSteerForTheEdgeFallsOn)
{
    for (const float speed : { 10.0f, 50.0f })
        for (const Vec3d& wishDir : { Vec3d::Zero(), Vec3d(-0.2f, 0, 0), Vec3d(0.2f, 0, 0) })
        {
            EndlessFall fx(4.5f);
            const EntityId faller = fx.Falling(Vec3d(0.55f, 1.2f, 0.0f), speed);
            const int ticks = 60;
            fx.Fall(faller, wishDir, ticks, speed);
            EXPECT_GT(fx.Crossings(faller), 1u) << speed;
            EXPECT_EQ(fx.PutOnRim(), 0u) << speed << " m/s, steering " << wishDir.X;
        }
}

// At the east edge, on the pass after it first fell through.
TEST(EndlessFall, SteeringAwayFromAlongOrTooWeaklyForTheEdgeItTouchesDoesNotCatchIt)
{
    for (const Vec3d& wishDir : { -kEast, Vec3d(0, 0, 1), kEast * 0.45f })
    {
        EndlessFall fx(4.5f);
        const EntityId faller = fx.Falling(Vec3d(0.65f, 1.2f, 0.0f), 50.0f);
        fx.Fall(faller, Vec3d::Zero(), 4, 50.0f);
        ASSERT_EQ(fx.Crossings(faller), 1u);
        fx.Fall(faller, wishDir, 6, 50.0f);
        EXPECT_GE(fx.Crossings(faller), 2u);
        EXPECT_EQ(fx.PutOnRim(), 0u) << wishDir.X << ", " << wishDir.Z;
    }
}

TEST(FloorOpening, OnePutOnTheRimBecauseTheLinkRefusedItIsNotCaughtAgain)
{
    FloorWorld fx;
    ZoneParticipation asleep = kPlayed;
    asleep.Logic = false;
    fx.SetParticipation(kHall, asleep);
    const EntityId faller = fx.Character(Vec3d(0.6f, 2.0f, 0.0f), fx.PartitionOf(kRoom));
    World& world = fx.Runtime.Entities();
    world.AddComponent<CrossesZones>(faller);
    world.TryGet<LinkCrossing>(faller)->FellThrough = true;
    world.TryGet<MovementIntent>(faller)->WishDir = kEast;
    fx.Walk(faller, Vec3d::Zero(), 90);
    EXPECT_EQ(fx.Stats().PutOnRim, 1u);
    EXPECT_FALSE(std::as_const(world).TryGet<LinkCrossing>(faller)->FellThrough);
    fx.ExpectStandingInTheRoom(faller, "refused");
}

TEST(FloorOpening, AnEndThatLetsNobodyInCatchesNobody)
{
    for (const float speed : { 5.0f, 20.0f, 50.0f })
    {
        FloorWorld fx({ 1.0f, 1.0f }, DockDirectionBToA);
        const EntityId faller = fx.Character(Vec3d(0.6f, 2.0f, 0.0f), PersistentStoragePartition);
        World& world = fx.Runtime.Entities();
        world.TryGet<KinematicState>(faller)->Velocity = Vec3d(0.0f, -speed, 0.0f);
        world.TryGet<LinkCrossing>(faller)->FellThrough = true;
        world.TryGet<MovementIntent>(faller)->WishDir = kEast;
        fx.Walk(faller, Vec3d::Zero(), 90);
        EXPECT_EQ(fx.Stats().PutOnRim, 0u) << speed;
        EXPECT_NEAR(fx.Centre(faller).X, 0.6f, 0.05f) << speed;
        fx.ExpectStandingInTheRoom(faller, "closed");
    }
}

TEST(EndlessFall, TheFirstWayInIsNeverCaught)
{
    // Each comes down on the rim as it steers for it.
    for (const auto& [speed, from] : { std::pair(5.0f, 0.0f), std::pair(30.0f, 0.55f) })
    {
        EndlessFall fx(4.5f);
        const EntityId jumper = fx.Falling(Vec3d(from, 2.5f, 0.0f), speed);
        for (int tick = 0; tick < 60 && fx.Crossings(jumper) == 0; ++tick)
            fx.Fall(jumper, kEast, 1, 50.0f);
        EXPECT_EQ(fx.Crossings(jumper), 1u) << speed;
        EXPECT_EQ(fx.PutOnRim(), 0u) << speed;
    }
}

TEST(EndlessFall, ASideWithAWallLetsItFallOnAndTheOpenSideCatchesIt)
{
    EndlessFall fx(4.5f);
    (void)AddStaticBox(fx.Physics, Vec3d(0.25f, 2.0f, 4.0f), Vec3d(EndlessFall::kHalf + 0.3f, 2.0f, 0.0f));
    const EntityId faller = fx.Falling(Vec3d(0.0f, 1.2f, 0.0f), 30.0f);
    fx.Fall(faller, Vec3d::Zero(), 30, 30.0f);
    fx.Fall(faller, kEast, 90, 30.0f);
    EXPECT_EQ(fx.PutOnRim(), 0u);
    EXPECT_FALSE(fx.StandsOnTheFloor(faller));

    fx.Fall(faller, -kEast, 90, 30.0f);
    EXPECT_EQ(fx.PutOnRim(), 1u);
    EXPECT_LT(fx.Centre(faller).X, -EndlessFall::kHalf);
}

TEST(FloorOpening, StandingEndsAFallThroughLinks)
{
    FloorWorld fx;
    const auto fell = [&](EntityId character) {
        return std::as_const(fx.Runtime.Entities()).TryGet<LinkCrossing>(character)->FellThrough;
    };
    const EntityId walker = fx.Standing(0.0f);
    for (int tick = 0; tick < 60 && fx.Crossings(walker) == 0; ++tick)
        fx.Walk(walker, Vec3d::Zero());
    ASSERT_EQ(fx.Crossings(walker), 1u);
    fx.Walk(walker, Vec3d::Zero(), 20);
    EXPECT_TRUE(fell(walker)) << "in the air, clear of the ceiling";
    fx.Walk(walker, Vec3d::Zero(), 120);
    ASSERT_EQ(fx.Support(walker), SupportKind::Stable);
    EXPECT_FALSE(fell(walker));
}

TEST(EndlessFall, TheBulkPassAndTheSharedStepCatchItOnTheSameTickAtTheSamePlace)
{
    EndlessFall stepped(4.5f);
    EndlessFall bulk(4.5f);
    stepped.Movers.RecordSweeps(false);
    const EntityId replayed = stepped.Falling(Vec3d(0.0f, 1.2f, 0.0f), 40.0f);
    const EntityId live = bulk.Falling(Vec3d(0.0f, 1.2f, 0.0f), 40.0f);
    for (int tick = 0; tick < 240; ++tick)
    {
        MovementIntent intent;
        intent.WishDir = tick < 30 ? Vec3d::Zero() : kEast;
        *bulk.Runtime.Entities().TryGet<MovementIntent>(live) = intent;
        StepBothWays(stepped, replayed, bulk, live, intent, static_cast<std::uint64_t>(tick));
        ASSERT_LT((stepped.Centre(replayed) - bulk.Centre(live)).Magnitude(), 1e-4f) << "tick " << tick;
        ASSERT_EQ(stepped.PutOnRim(), bulk.PutOnRim()) << "tick " << tick;
    }
    EXPECT_EQ(stepped.PutOnRim(), 1u);
}
