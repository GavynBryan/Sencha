#include <ecs/WorldComponentSchema.h>
#include <world/ArrivalPoint.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/scene/SceneInstance.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <optional>

namespace
{
    struct ArrivalPointWorld
    {
        ArrivalPointWorld()
            : Schema([] {
                WorldComponentSchema schema;
                schema.Add<LocalTransform>();
                schema.Add<WorldTransform>();
                schema.Add<Parent>();
                schema.Add<SceneInstance>();
                schema.Add<PersistentIdComponent>();
                schema.Add<ArrivalPoint>();
                schema.Seal();
                return schema;
            }())
            , Runtime(Schema)
        {
        }

        EntityId Member(SceneInstanceId placement, std::uint64_t id, Vec3d at, bool point)
        {
            World& world = Runtime.Entities();
            const EntityId entity = world.CreateEntity();
            world.AddComponent<SceneInstance>(entity, SceneInstance{ {}, placement });
            world.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ PersistentEntityId{ id } });
            Transform3f place = Transform3f::Identity();
            place.Position = at;
            world.AddComponent<LocalTransform>(entity, LocalTransform{ place });
            if (point)
                world.AddComponent<ArrivalPoint>(entity, ArrivalPoint{ .Name = InlineString<64>("station") });
            return entity;
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
    };

    constexpr SceneInstanceId kFirstStation{ 0x100 };
    constexpr SceneInstanceId kSecondStation{ 0x200 };
}

TEST(ArrivalPoint, EachPlacedStationArrivesAtItsOwnArrivalPointWhicheverHasTheLowerId)
{
    ArrivalPointWorld w;
    const World& world = w.Runtime.Entities();
    const EntityId firstStation = w.Member(kFirstStation, 0x110, Vec3d(0.0, 0.0, 0.0), false);
    const EntityId firstArrival = w.Member(kFirstStation, 0x111, Vec3d(0.0, 1.0, 1.5), true);
    const EntityId secondStation = w.Member(kSecondStation, 0x210, Vec3d(10.0, 0.0, 0.0), false);
    const EntityId secondArrival = w.Member(kSecondStation, 0x211, Vec3d(10.0, 1.0, 1.5), true);

    const std::optional<ArrivalPointPlace> first = FindArrivalPointOf(world, firstStation);
    const std::optional<ArrivalPointPlace> second = FindArrivalPointOf(world, secondStation);
    ASSERT_TRUE(first.has_value() && second.has_value());
    EXPECT_EQ(first->Entity, firstArrival);
    EXPECT_EQ(second->Entity, secondArrival) << "the station with the higher ids arrived at the other's arrival point";
    EXPECT_NEAR(second->Place.Position.X, 10.0, 1e-6);

    const std::optional<ArrivalPointPlace> byName = FindArrivalPoint(world, "station");
    ASSERT_TRUE(byName.has_value());
    EXPECT_EQ(byName->Entity, firstArrival) << "a name is shared, so it cannot tell the stations apart";

    const std::optional<ArrivalPointPlace> byId = FindArrivalPoint(world, PersistentEntityId{ 0x211 });
    ASSERT_TRUE(byId.has_value());
    EXPECT_EQ(byId->Entity, secondArrival);
    EXPECT_FALSE(FindArrivalPoint(world, PersistentEntityId{ 0x210 }).has_value()) << "the station is no arrival point";
}

TEST(ArrivalPoint, AnEntityNamesItsOwnArrivalPointAndAPlacementWithTwoNamesNone)
{
    ArrivalPointWorld w;
    World& world = w.Runtime.Entities();
    const EntityId alone = w.Member(kFirstStation, 0x110, Vec3d(0.0, 0.0, 0.0), true);
    EXPECT_EQ(FindArrivalPointOf(world, alone)->Entity, alone);

    const EntityId station = w.Member(kSecondStation, 0x210, Vec3d(0.0, 0.0, 0.0), false);
    (void)w.Member(kSecondStation, 0x211, Vec3d(0.0, 0.0, 1.0), true);
    (void)w.Member(kSecondStation, 0x212, Vec3d(0.0, 0.0, 2.0), true);
    EXPECT_FALSE(FindArrivalPointOf(world, station).has_value()) << "two arrival points in one placement chose one";

    const EntityId unplaced = world.CreateEntity();
    EXPECT_FALSE(FindArrivalPointOf(world, unplaced).has_value());
}
