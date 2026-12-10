// What stands in a zone other than the one storing it: recorded where a crossing
// keeps it stored, found by the views of the zone it stands in, and forgotten
// when it dies, moves storage, crosses home or the zone it stands in goes.

#include "LinkedZonesFixture.h"

#include <core/logging/ILogSink.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <zone/CrossingAdmission.h>
#include <zone/DisplacedEntities.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace linked_zones;

namespace
{
constexpr ZoneId kRoom{ 0x91 };
constexpr ZoneId kHall{ 0x92 };

struct WarningLines final : ILogSink
{
    void Write(LogLevel level, std::string_view, std::string_view message) override
    {
        if (level == LogLevel::Warning)
            Lines.emplace_back(message);
    }

    std::vector<std::string> Lines;
};

struct TwoZones
{
    LinkedZones Zones;

    TwoZones()
    {
        Zones.Import(kRoom, ZoneWith({}));
        Zones.Import(kHall, ZoneWith({}));
    }

    World& Entities() { return Zones.Entities(); }
    StoragePartitionId Room() { return Zones.PartitionOf(kRoom); }
    StoragePartitionId Hall() { return Zones.PartitionOf(kHall); }
    DisplacedEntities& Displaced()
    {
        World& world = Entities();
        return world.HasResource<DisplacedEntities>() ? world.GetResource<DisplacedEntities>()
                                                      : world.AddResource<DisplacedEntities>();
    }

    EntityId InRoom() { return Entities().CreateEntity(Room()); }

    // The room entity noted standing in the hall.
    EntityId StandingInTheHall()
    {
        const EntityId entity = InRoom();
        EXPECT_TRUE(Displaced().Note(Entities(), std::span(&entity, 1), kHall, Hall()));
        return entity;
    }

    std::vector<EntityId> SeenFrom(std::initializer_list<StoragePartitionId> partitions)
    {
        StoragePartitionSet set;
        for (const StoragePartitionId partition : partitions)
            set.Add(partition);
        std::vector<EntityId> seen;
        CollectDisplacedInto(Entities(), set, seen);
        return seen;
    }

    void Detach(ZoneId zone)
    {
        ASSERT_TRUE(Zones.Runtime.RequestDetach(zone));
        Zones.FinishResidency();
    }

    void Prune(Logger* log = nullptr) { Displaced().Prune(Zones.Runtime, log); }
};

CrossingEnd ExitInto(ZoneId zone, StoragePartitionId partition)
{
    return CrossingEnd{ .Directions = DockDirectionBoth, .ExitZone = zone, .ExitPartition = partition };
}
} // namespace

TEST(DisplacedEntities, AViewOfTheZoneItStandsInFindsItAndNoOtherViewDoes)
{
    TwoZones world;
    const EntityId bolt = world.StandingInTheHall();
    EXPECT_EQ(world.SeenFrom({ world.Hall(), PersistentStoragePartition }), std::vector<EntityId>{ bolt });
    EXPECT_TRUE(world.SeenFrom({ world.Room(), PersistentStoragePartition }).empty())
        << "the room's own extraction already holds it";
    EXPECT_TRUE(world.SeenFrom({ world.Room(), world.Hall() }).empty()) << "never twice in one view";
    EXPECT_TRUE(world.SeenFrom({ PersistentStoragePartition }).empty());
}

TEST(DisplacedEntities, AWorldWithNoneFindsNothing)
{
    TwoZones world;
    std::vector<EntityId> seen{ EntityId{} };
    StoragePartitionSet hall;
    hall.Add(world.Hall());
    CollectDisplacedInto(world.Entities(), hall, seen);
    EXPECT_TRUE(seen.empty());
}

TEST(DisplacedEntities, DestroyingItRemovesIt)
{
    TwoZones world;
    const EntityId bolt = world.StandingInTheHall();
    world.Entities().DestroyEntity(bolt);
    EXPECT_TRUE(world.SeenFrom({ world.Hall() }).empty()) << "found nowhere from the moment it dies";
    world.Prune();
    EXPECT_TRUE(world.Displaced().Entries().empty());

    const EntityId reused = world.InRoom();
    EXPECT_EQ(reused.Index, bolt.Index) << "the slot is reused under a new generation";
    EXPECT_TRUE(world.SeenFrom({ world.Hall() }).empty());
}

TEST(DisplacedEntities, MovingItsStorageRemovesIt)
{
    TwoZones world;
    const EntityId bolt = world.StandingInTheHall();
    ASSERT_TRUE(world.Zones.Runtime.MoveEntityToZone(bolt, kHall));
    EXPECT_TRUE(world.SeenFrom({ world.Hall() }).empty()) << "the hall's own extraction holds it now";
    world.Prune();
    EXPECT_TRUE(world.Displaced().Entries().empty());
}

TEST(DisplacedEntities, TheZoneItStandsInUnloadingRemovesIt)
{
    TwoZones world;
    const EntityId bolt = world.StandingInTheHall();
    const StoragePartitionId hall = world.Hall();
    world.Detach(kHall);
    world.Prune();
    EXPECT_TRUE(world.Entities().IsAlive(bolt));
    EXPECT_TRUE(world.Displaced().Entries().empty());

    // The hall's partition may go to the next zone imported; nothing stands in that one.
    constexpr ZoneId kCellar{ 0x93 };
    world.Zones.Import(kCellar, ZoneWith({}));
    ASSERT_EQ(world.Zones.PartitionOf(kCellar), hall);
    EXPECT_TRUE(world.SeenFrom({ hall }).empty());
}

TEST(DisplacedEntities, ARecordWhoseZoneLostItsPartitionBeforeAPruneIsDropped)
{
    TwoZones world;
    (void)world.StandingInTheHall();
    const StoragePartitionId hall = world.Hall();
    world.Detach(kHall);
    constexpr ZoneId kCellar{ 0x93 };
    world.Zones.Import(kCellar, ZoneWith({}));
    ASSERT_EQ(world.Zones.PartitionOf(kCellar), hall) << "reused before the frame's prune";
    world.Prune();
    EXPECT_TRUE(world.Displaced().Entries().empty());
}

TEST(DisplacedEntities, TheZoneStoringItUnloadingRemovesIt)
{
    TwoZones world;
    const EntityId bolt = world.StandingInTheHall();
    world.Detach(kRoom);
    EXPECT_FALSE(world.Entities().IsAlive(bolt));
    world.Prune();
    EXPECT_TRUE(world.Displaced().Entries().empty());
}

TEST(DisplacedEntities, TearingTheWorldDownLeavesNothing)
{
    TwoZones world;
    (void)world.StandingInTheHall();
    (void)world.StandingInTheHall();
    world.Detach(kRoom);
    world.Detach(kHall);
    world.Prune();
    EXPECT_TRUE(world.Displaced().Entries().empty());
}

TEST(DisplacedEntities, AGroupIsRecordedWholeUnderItsRoot)
{
    TwoZones world;
    const EntityId root = world.InRoom();
    const EntityId trail = world.InRoom();
    const std::vector<EntityId> group{ root, trail };
    ASSERT_TRUE(world.Displaced().Note(world.Entities(), group, kHall, world.Hall()));
    EXPECT_EQ(world.SeenFrom({ world.Hall() }), group);
    ASSERT_TRUE(world.Displaced().Note(world.Entities(), group, kHall, world.Hall()));
    EXPECT_EQ(world.Displaced().Entries().size(), 2u) << "noting it again replaces it";
    world.Displaced().Forget(root);
    EXPECT_TRUE(world.Displaced().Entries().empty());
}

TEST(DisplacedEntities, AtTheLimitAGroupIsRefusedWholeCountedAndLoggedOnceAtEachEnd)
{
    TwoZones world;
    LoggingProvider logging;
    WarningLines& warnings = logging.AddSink<WarningLines>();
    Logger& log = logging.GetLogger<DisplacedEntities>();
    std::vector<EntityId> noted;
    for (std::size_t i = 0; i + 1 < kMaxDisplacedEntities; ++i)
        noted.push_back(world.StandingInTheHall());
    ASSERT_EQ(world.Displaced().Entries().size(), kMaxDisplacedEntities - 1);

    const std::vector<EntityId> pair{ world.InRoom(), world.InRoom() };
    EXPECT_FALSE(world.Displaced().Note(world.Entities(), pair, kHall, world.Hall())) << "one past the limit";
    EXPECT_EQ(world.Displaced().Entries().size(), kMaxDisplacedEntities - 1) << "none of the group";
    const EntityId last = world.InRoom();
    EXPECT_TRUE(world.Displaced().Note(world.Entities(), std::span(&last, 1), kHall, world.Hall()))
        << "exactly at the limit";
    EXPECT_EQ(world.Displaced().Entries().size(), kMaxDisplacedEntities);
    const EntityId over = world.InRoom();
    EXPECT_FALSE(world.Displaced().Note(world.Entities(), std::span(&over, 1), kHall, world.Hall()));
    EXPECT_EQ(world.Displaced().Refused(), 2u);
    EXPECT_EQ(world.SeenFrom({ world.Hall() }).size(), kMaxDisplacedEntities)
        << "what was recorded is still drawn";

    world.Prune(&log);
    ASSERT_EQ(warnings.Lines.size(), 1u) << "when the run of refusals started";

    world.Entities().DestroyEntity(noted.front());
    EXPECT_TRUE(world.Displaced().Note(world.Entities(), std::span(&over, 1), kHall, world.Hall()))
        << "a full table drops what died before refusing";
    world.Prune(&log);
    EXPECT_EQ(warnings.Lines.size(), 2u) << "and when it ended";
}

TEST(DisplacedEntities, ACrossingThatKeepsItStoredRecordsTheZoneItEnters)
{
    TwoZones world;
    const EntityId bolt = world.InRoom();
    RecordWhereItStands(world.Entities(), std::span(&bolt, 1), ExitInto(kHall, world.Hall()), CrossingAdmission{});
    ASSERT_EQ(world.Displaced().Entries().size(), 1u);
    EXPECT_EQ(world.Displaced().Entries()[0].Zone, kHall);

    RecordWhereItStands(world.Entities(), std::span(&bolt, 1), ExitInto(kRoom, world.Room()), CrossingAdmission{});
    EXPECT_TRUE(world.Displaced().Entries().empty()) << "crossing back into the zone storing it";
}

TEST(DisplacedEntities, ACrossingThatMovesItOrStartsFromThePersistentPartitionRecordsNothing)
{
    TwoZones world;
    const EntityId pawn = world.StandingInTheHall();
    RecordWhereItStands(world.Entities(), std::span(&pawn, 1), ExitInto(kHall, world.Hall()),
                        CrossingAdmission{ .Transfer = kHall });
    EXPECT_TRUE(world.Displaced().Entries().empty()) << "it will be stored in the zone it enters";

    const EntityId persistent = world.Entities().CreateEntity(PersistentStoragePartition);
    RecordWhereItStands(world.Entities(), std::span(&persistent, 1), ExitInto(kHall, world.Hall()),
                        CrossingAdmission{});
    EXPECT_TRUE(world.Displaced().Entries().empty()) << "every view draws the persistent partition";
}
