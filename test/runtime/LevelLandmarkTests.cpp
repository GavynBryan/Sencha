#include <ecs/WorldComponentSchema.h>
#include <world/LevelLandmark.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/scene/SceneInstance.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <optional>

namespace
{
    struct LandmarkWorld
    {
        LandmarkWorld()
            : Schema([] {
                WorldComponentSchema schema;
                schema.Add<LocalTransform>();
                schema.Add<WorldTransform>();
                schema.Add<Parent>();
                schema.Add<SceneInstance>();
                schema.Add<PersistentIdComponent>();
                schema.Add<LevelLandmark>();
                schema.Seal();
                return schema;
            }())
            , Runtime(Schema)
        {
        }

        EntityId Member(SceneInstanceId placement, std::uint64_t id, Vec3d at, bool landmark)
        {
            World& world = Runtime.Entities();
            const EntityId entity = world.CreateEntity();
            world.AddComponent<SceneInstance>(entity, SceneInstance{ {}, placement });
            world.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ PersistentEntityId{ id } });
            Transform3f place = Transform3f::Identity();
            place.Position = at;
            world.AddComponent<LocalTransform>(entity, LocalTransform{ place });
            if (landmark)
                world.AddComponent<LevelLandmark>(entity, LevelLandmark{ .Name = InlineString<64>("station") });
            return entity;
        }

        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
    };

    constexpr SceneInstanceId kFirstStation{ 0x100 };
    constexpr SceneInstanceId kSecondStation{ 0x200 };
}

TEST(LevelLandmark, EachPlacedStationArrivesAtItsOwnLandmarkWhicheverHasTheLowerId)
{
    LandmarkWorld w;
    const World& world = w.Runtime.Entities();
    const EntityId firstStation = w.Member(kFirstStation, 0x110, Vec3d(0.0, 0.0, 0.0), false);
    const EntityId firstLandmark = w.Member(kFirstStation, 0x111, Vec3d(0.0, 1.0, 1.5), true);
    const EntityId secondStation = w.Member(kSecondStation, 0x210, Vec3d(10.0, 0.0, 0.0), false);
    const EntityId secondLandmark = w.Member(kSecondStation, 0x211, Vec3d(10.0, 1.0, 1.5), true);

    const std::optional<LevelLandmarkPlace> first = FindLevelLandmarkOf(world, firstStation);
    const std::optional<LevelLandmarkPlace> second = FindLevelLandmarkOf(world, secondStation);
    ASSERT_TRUE(first.has_value() && second.has_value());
    EXPECT_EQ(first->Entity, firstLandmark);
    EXPECT_EQ(second->Entity, secondLandmark) << "the station with the higher ids arrived at the other's landmark";
    EXPECT_NEAR(second->Place.Position.X, 10.0, 1e-6);

    const std::optional<LevelLandmarkPlace> byName = FindLevelLandmark(world, "station");
    ASSERT_TRUE(byName.has_value());
    EXPECT_EQ(byName->Entity, firstLandmark) << "a name is shared, so it cannot tell the stations apart";

    const std::optional<LevelLandmarkPlace> byId = FindLevelLandmark(world, PersistentEntityId{ 0x211 });
    ASSERT_TRUE(byId.has_value());
    EXPECT_EQ(byId->Entity, secondLandmark);
    EXPECT_FALSE(FindLevelLandmark(world, PersistentEntityId{ 0x210 }).has_value()) << "the station is no landmark";
}

TEST(LevelLandmark, AnEntityNamesItsOwnLandmarkAndAPlacementWithTwoNamesNone)
{
    LandmarkWorld w;
    World& world = w.Runtime.Entities();
    const EntityId alone = w.Member(kFirstStation, 0x110, Vec3d(0.0, 0.0, 0.0), true);
    EXPECT_EQ(FindLevelLandmarkOf(world, alone)->Entity, alone);

    const EntityId station = w.Member(kSecondStation, 0x210, Vec3d(0.0, 0.0, 0.0), false);
    (void)w.Member(kSecondStation, 0x211, Vec3d(0.0, 0.0, 1.0), true);
    (void)w.Member(kSecondStation, 0x212, Vec3d(0.0, 0.0, 2.0), true);
    EXPECT_FALSE(FindLevelLandmarkOf(world, station).has_value()) << "two landmarks in one placement chose one";

    const EntityId unplaced = world.CreateEntity();
    EXPECT_FALSE(FindLevelLandmarkOf(world, unplaced).has_value());
}
