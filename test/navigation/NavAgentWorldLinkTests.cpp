// Agents routed through a world link whose two apertures stand in their own zone:
// the cook gives the zone a navigation link each way, the agent walks into the
// aperture, the character crossing relocates it, and the order it was given
// carries on from the far side.

#include "NavAgentHarness.h"

#include <assets/cook/WorldLinkNavigation.h>
#include <math/Angle.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/LinkCrossingLog.h>
#include <navigation/NavTraversal.h>
#include <world/GravityFrame.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentIdComponent.h>
#include <zone/CrossingAdmission.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldConnectionComponents.h>
#include <zone/ZonePackageImporter.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
    constexpr ZoneId kHarnessZone{ 0x5eed };
    constexpr LinkId kDoor{ 0xd1 };
    constexpr PersistentEntityId kRoomAperture{ 0x710 };
    constexpr PersistentEntityId kHallAperture{ 0x720 };
    const Vec2d kHalf{ 1.0f, 2.0f };

    Transform3f At(const Vec3d& position, float yawDegrees)
    {
        return Transform3f{ position, Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees)), Vec3d::One() };
    }

    // The room's aperture stands at x = 9.5 facing back into the room (-X); the
    // hall's at x = 30.5 facing into the hall (+X). Walking +X into one comes out
    // walking +X from the other.
    const Transform3f kRoomDoor = At(Vec3d(9.5f, 2.0f, 5.0f), 90.0f);
    const Transform3f kHallDoor = At(Vec3d(30.5f, 2.0f, 5.0f), -90.0f);

    NavTestGeometry RoomAndHall(bool corridor)
    {
        NavTestGeometry g;
        g.AddFloor(0.0f, 0.0f, 10.0f, 10.0f);
        g.AddFloor(30.0f, 0.0f, 40.0f, 10.0f);
        if (corridor)
        {
            g.AddFloor(0.0f, 10.0f, 2.0f, 14.0f);
            g.AddFloor(0.0f, 14.0f, 40.0f, 16.0f);
            g.AddFloor(38.0f, 10.0f, 40.0f, 14.0f);
        }
        return g;
    }

    // What the world cook gives the zone for its link, from the frames it cooks.
    std::vector<NavLinkRecord> DoorNavigation(ZoneId zone, const Transform3f& hallDoor = kHallDoor)
    {
        ZoneHeader header;
        header.Id = zone;
        header.Links.push_back(LinkEndpoint{ .Id = kDoor, .OwnerZone = zone, .OtherZone = zone,
                                             .Side = DockSide::A, .Aperture = MakeApertureFrame(kRoomDoor, kHalf) });
        header.Links.push_back(LinkEndpoint{ .Id = kDoor, .OwnerZone = zone, .OtherZone = zone,
                                             .Side = DockSide::B, .Aperture = MakeApertureFrame(hallDoor, kHalf) });
        return WorldLinkNavLinks(header);
    }

    // The apertures in the zone and the link naming them in the world.
    void AuthorDoor(NavAgentHarness& harness, const Transform3f& hallDoor = kHallDoor,
                    LinkGravity gravity = LinkGravity::Preserved)
    {
        EntityBuildPackage apertures;
        for (const auto& [id, pose] : { std::pair{ kRoomAperture, kRoomDoor }, std::pair{ kHallAperture, hallDoor } })
        {
            const PackageEntityId entity = apertures.CreateEntity();
            EXPECT_TRUE(apertures.AddComponent<PersistentIdComponent>(entity, { id }));
            EXPECT_TRUE(apertures.SetPersistentId(entity, id));
            EXPECT_TRUE(apertures.AddComponent<LocalTransform>(entity, LocalTransform{ pose }));
            EXPECT_TRUE(apertures.AddComponent<LinkAperture>(entity, LinkAperture{ kHalf }));
        }
        ZoneImportError error;
        ASSERT_TRUE(ImportPackageIntoPartition(harness.Entities(), harness.Schema, apertures, harness.Partition,
                                               ZoneStateScope{}, &error))
            << error.Message;

        WorldLink door;
        door.Id = kDoor;
        door.ZoneA = harness.Zone;
        door.ZoneB = harness.Zone;
        door.EndpointA.Target = kRoomAperture;
        door.EndpointB.Target = kHallAperture;
        door.Gravity = gravity;
        EntityBuildPackage links;
        EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), door));
        ASSERT_TRUE(ImportPackageIntoPartition(harness.Entities(), harness.Schema, links, PersistentStoragePartition,
                                               ZoneStateScope{}, &error))
            << error.Message;
    }

    struct Walk
    {
        bool Ended = false;
        float FarthestZ = 0.0f;
        std::vector<NavAgentPhase> Phases;
    };

    Walk WalkTo(NavAgentHarness& harness, EntityId agent, const Vec3d& point, int ticks)
    {
        Walk walk;
        (void)harness.GoTo(agent, point);
        walk.Ended = harness.StepUntil([&] {
            walk.FarthestZ = std::max(walk.FarthestZ, harness.Position(agent).Z);
            const NavAgentPhase phase = harness.Progress(agent).Phase;
            if (walk.Phases.empty() || walk.Phases.back() != phase)
                walk.Phases.push_back(phase);
            return harness.HasEnded(agent);
        }, ticks);
        return walk;
    }
}

TEST(NavAgentWorldLink, TheCookGivesTheZoneALinkEachWayInFrontOfEachAperture)
{
    const std::vector<NavLinkRecord> links = DoorNavigation(kHarnessZone);
    ASSERT_EQ(links.size(), 2u);
    const auto through = [&](const Vec3d& entry) {
        return std::ranges::find_if(links, [&](const NavLinkRecord& link) { return (link.Entry - entry).Magnitude() < 1e-3f; });
    };
    const auto fromRoom = through(Vec3d(8.5f, 0.0f, 5.0f));
    ASSERT_NE(fromRoom, links.end()) << "a stand-off in front of the room's aperture, on its floor";
    EXPECT_NEAR((fromRoom->Exit - Vec3d(31.5f, 0.0f, 5.0f)).Magnitude(), 0.0f, 1e-3f);
    EXPECT_EQ(fromRoom->Traversal, kNavWorldLinkTraversal);
    EXPECT_EQ(fromRoom->Directions, NavLinkDirectionForward);
    EXPECT_NE(through(Vec3d(31.5f, 0.0f, 5.0f)), links.end()) << "and back";
    EXPECT_EQ(fromRoom->Id, NavWorldLinkId(kDoor, DockSide::A)) << "the id the executor finds its aperture by";
    EXPECT_NE(links[0].Id, links[1].Id);
    EXPECT_EQ(DoorNavigation(kHarnessZone)[0].Id, links[0].Id) << "the same link cooks to the same ids";
}

TEST(NavAgentWorldLink, AnAgentTakesTheLinkWhenItIsShorterAndCarriesOnFromTheFarSide)
{
    NavAgentHarness harness(RoomAndHall(true), DoorNavigation(kHarnessZone));
    AuthorDoor(harness);
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f), { kNavWorldLinkTraversal });
    const Vec3d goal(36.0f, 0.0f, 5.0f);

    const Walk walk = WalkTo(harness, agent, goal, 60 * 20);
    ASSERT_TRUE(walk.Ended);
    EXPECT_EQ(harness.Progress(agent).Phase, NavAgentPhase::Arrived)
        << "failure " << static_cast<int>(harness.Progress(agent).Failure);
    EXPECT_EQ(EnsureLinkCrossings(harness.Entities()).Stats.Commits, 1u) << "it went through the aperture";
    EXPECT_LT(walk.FarthestZ, 10.0f) << "never round by the corridor";
    EXPECT_NE(std::ranges::find(walk.Phases, NavAgentPhase::Traversing), walk.Phases.end());
    EXPECT_LT(NavPlanarDistance(harness.Position(agent), goal), 1.0f)
        << "the order's point stayed where it was given, on the far side";
}

TEST(NavAgentWorldLink, AnAgentWithoutTheKindWalksRoundAndNeverCrosses)
{
    NavAgentHarness harness(RoomAndHall(true), DoorNavigation(kHarnessZone));
    AuthorDoor(harness);
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f));
    const Vec3d goal(36.0f, 0.0f, 5.0f);

    const Walk walk = WalkTo(harness, agent, goal, 60 * 40);
    ASSERT_TRUE(walk.Ended);
    EXPECT_EQ(harness.Progress(agent).Phase, NavAgentPhase::Arrived)
        << "failure " << static_cast<int>(harness.Progress(agent).Failure);
    EXPECT_EQ(EnsureLinkCrossings(harness.Entities()).Stats.Commits, 0u);
    EXPECT_GT(walk.FarthestZ, 14.0f) << "by the corridor";
}

TEST(NavAgentWorldLink, WithNoOtherWayAnAgentDeniedTheKindHasNoRoute)
{
    NavAgentHarness harness(RoomAndHall(false), DoorNavigation(kHarnessZone));
    AuthorDoor(harness);
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f));
    const Walk walk = WalkTo(harness, agent, Vec3d(36.0f, 0.0f, 5.0f), 60 * 5);
    ASSERT_TRUE(walk.Ended);
    EXPECT_EQ(harness.Progress(agent).Phase, NavAgentPhase::Failed);
    EXPECT_EQ(harness.Progress(agent).LastQuery, NavStatus::NoPath);
}

// Carrying gravity makes no way for an agent that an ordinary link would not: it stands along the World's up alone.
TEST(NavAgentWorldLink, ALinkThatWouldCarryAnAgentOntoAWallIsNoRouteAndHoldsOnePushedIn)
{
    const Transform3f onItsSide{ kHallDoor.Position, kHallDoor.Rotation * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(90.0f)),
                                 Vec3d::One() };
    EXPECT_TRUE(DoorNavigation(kHarnessZone, onItsSide).empty()) << "the cook gives it no navigation link";

    NavAgentHarness harness(RoomAndHall(false), DoorNavigation(kHarnessZone, onItsSide));
    AuthorDoor(harness, onItsSide, LinkGravity::Carried);
    const EntityId agent = harness.SpawnAgent(Vec3d(2.0f, 0.0f, 5.0f), { kNavWorldLinkTraversal });
    const Walk walk = WalkTo(harness, agent, Vec3d(36.0f, 0.0f, 5.0f), 60 * 5);
    ASSERT_TRUE(walk.Ended);
    EXPECT_EQ(harness.Progress(agent).LastQuery, NavStatus::NoPath);

    const ResolvedLink& door = harness.Entities().GetResource<ResolvedLinks>().Active()[0];
    EXPECT_EQ(AdmitCrossing(harness.Entities(), agent, CrossingEndOf(EndOf(door, DockSide::A))).Refusal,
              CrossingRefusal::NotUpright);
    EXPECT_TRUE(TurnsNothing(GravityFrameOf(harness.Entities(), agent)));
}
