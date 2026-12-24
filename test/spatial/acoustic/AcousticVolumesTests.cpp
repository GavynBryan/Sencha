#include <ecs/World.h>
#include <physics/components/Collider.h>
#include <spatial/acoustic/AcousticVolumeSystem.h>
#include <spatial/acoustic/ZoneAcoustics.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace
{
Collider SensorBox(const Vec3d& halfExtents)
{
    return { .Shape = CollisionShape::MakeBox(halfExtents), .IsTrigger = true };
}

Collider SensorCube(float half) { return SensorBox({ half, half, half }); }

Transform3f At(const Vec3d& position)
{
    Transform3f place = Transform3f::Identity();
    place.Position = position;
    return place;
}

float RingSecondsAt(const AcousticVolumes& volumes, const Vec3d& position)
{
    const AcousticRoom* room = volumes.RoomAt(position);
    return room != nullptr ? room->RingSeconds : 0.0f;
}
} // namespace

TEST(AcousticVolumes, OfSeveralRoomsTheHighestPriorityCountsAndThenTheSmallest)
{
    AcousticVolumes volumes;
    volumes.Add(AcousticRoom{ .RingSeconds = 1.0f }, SensorCube(2.0f), At({}));
    volumes.Add(AcousticRoom{ .RingSeconds = 2.0f }, SensorCube(10.0f), At({}));
    volumes.Add(AcousticRoom{ .RingSeconds = 3.0f, .Priority = -1 }, SensorCube(1.0f), At({}));
    EXPECT_EQ(RingSecondsAt(volumes, {}), 1.0f);
    EXPECT_EQ(RingSecondsAt(volumes, { 5.0f, 0.0f, 0.0f }), 2.0f);
    EXPECT_EQ(volumes.RoomAt({ 11.0f, 0.0f, 0.0f }), nullptr);

    volumes.Add(AcousticRoom{ .RingSeconds = 4.0f, .Priority = 1 }, SensorCube(20.0f), At({}));
    EXPECT_EQ(RingSecondsAt(volumes, {}), 4.0f);
    volumes.Clear();
    EXPECT_EQ(volumes.RoomAt({}), nullptr);
}

TEST(AcousticVolumes, AreWhereTheirEntityPutsThem)
{
    Transform3f place = At({ 100.0f, 0.0f, 0.0f });
    place.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), std::numbers::pi_v<float> * 0.5f);
    place.Scale = Vec3d(1.0f, 1.0f, 4.0f);
    AcousticVolumes volumes;
    volumes.Add(AcousticRoom{}, SensorCube(1.0f), place);
    EXPECT_NE(volumes.RoomAt({ 103.5f, 0.0f, 0.0f }), nullptr) << "as long as its scale, the way it is turned";
    EXPECT_EQ(volumes.RoomAt({ 100.0f, 0.0f, 3.5f }), nullptr);
}

TEST(AcousticVolumes, OnlyASensorWithAShapeOfItsOwnHasAnInside)
{
    AcousticVolumes volumes;
    volumes.Add(AcousticRoom{}, { .Shape = CollisionShape::MakeBox({ 1.0f, 1.0f, 1.0f }) }, At({}));
    Collider cooked = SensorCube(1.0f);
    cooked.Mesh = CollisionShapeHandle{ 1 };
    ASSERT_TRUE(cooked.Mesh.IsValid());
    volumes.Add(AcousticRoom{}, cooked, At({}));
    volumes.Add(AcousticEdge{}, cooked, At({}));
    EXPECT_EQ(volumes.RoomAt({}), nullptr);
    EXPECT_EQ(volumes.DecibelsBetween({}, { 9.0f, 0.0f, 0.0f }), 0.0f);
}

TEST(AcousticVolumes, EveryEdgeBetweenTwoPlacesCounts)
{
    AcousticVolumes volumes;
    volumes.Add(AcousticEdge{ .Decibels = 10.0f }, SensorCube(1.0f), At({}));
    volumes.Add(AcousticEdge{ .Decibels = 7.0f }, SensorCube(5.0f), At({}));
    volumes.Add(AcousticEdge{ .Decibels = 3.0f }, SensorCube(1.0f), At({ 20.0f, 0.0f, 0.0f }));
    const Vec3d inner;
    const Vec3d outer(3.0f, 0.0f, 0.0f);
    const Vec3d outside(12.0f, 0.0f, 0.0f);
    const Vec3d other(20.0f, 0.0f, 0.0f);
    EXPECT_EQ(volumes.DecibelsBetween(inner, outer), 10.0f);
    EXPECT_EQ(volumes.DecibelsBetween(inner, outside), 17.0f);
    EXPECT_EQ(volumes.DecibelsBetween(other, inner), 20.0f) << "out of one and into another";
    EXPECT_EQ(volumes.DecibelsBetween(outer, outer + Vec3d(0.0f, 1.0f, 0.0f)), 0.0f);
    EXPECT_EQ(volumes.DecibelsBetween(outside, { -12.0f, 0.0f, 0.0f }), 0.0f) << "past both sides of it";
}

TEST(AcousticVolumes, AnEdgeIsHeldToWhatItsFieldAllows)
{
    const Vec3d outside(12.0f, 0.0f, 0.0f);
    AcousticVolumes volumes;
    volumes.Add(AcousticEdge{ .Decibels = 500.0f }, SensorCube(1.0f), At({}));
    EXPECT_EQ(volumes.DecibelsBetween({}, outside), 120.0f);
    volumes.Clear();
    volumes.Add(AcousticEdge{ .Decibels = -500.0f }, SensorCube(1.0f), At({}));
    EXPECT_EQ(volumes.DecibelsBetween({}, outside), -120.0f);
}

TEST(AcousticVolumeSystem, FollowsWhatIsPlacedAndForgetsWhatIsGone)
{
    World world;
    world.RegisterComponent<Collider>();
    world.RegisterComponent<WorldTransform>();
    world.RegisterComponent<AcousticRoom>();
    world.RegisterComponent<AcousticEdge>();
    const EntityId cave = world.CreateEntity();
    world.AddComponent<Collider>(cave, SensorCube(1.0f));
    world.AddComponent<WorldTransform>(cave, {});
    world.AddComponent<AcousticRoom>(cave, {});
    world.AddComponent<AcousticEdge>(cave, { .Decibels = 9.0f });

    AcousticVolumeSystem system;
    system.Update(world);
    const AcousticVolumes& volumes = world.GetResource<AcousticZones>().Volumes;
    const Vec3d away(50.0f, 0.0f, 0.0f);
    EXPECT_NE(volumes.RoomAt({}), nullptr);
    EXPECT_EQ(volumes.DecibelsBetween({}, away), 9.0f);

    world.TryGet<WorldTransform>(cave)->Value.Position = away;
    system.Update(world);
    EXPECT_EQ(volumes.RoomAt({}), nullptr);
    EXPECT_NE(volumes.RoomAt(away), nullptr);

    world.DestroyEntity(cave);
    system.Update(world);
    EXPECT_EQ(volumes.RoomAt(away), nullptr);
    EXPECT_EQ(volumes.DecibelsBetween({}, away), 0.0f);
}

TEST(AcousticVolumeSystem, AWorldWithoutTheComponentsHasNone)
{
    World world;
    AcousticVolumeSystem system;
    system.Update(world);
    EXPECT_EQ(world.GetResource<AcousticZones>().Volumes.RoomAt({}), nullptr);
}
