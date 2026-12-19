#include <gtest/gtest.h>

#include <physics/PhysicsWorld.h>

TEST(BodyDistance, TwoBodiesAreWithinADistanceWhetherOrNotTheyMeet)
{
    PhysicsWorld world;
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    const PhysicsBodyId a = world.AddBody(box);
    box.Position = Vec3d(1.1f, 0.0f, 0.0f);
    const PhysicsBodyId b = world.AddBody(box);
    world.ExcludePair(a, b);
    EXPECT_TRUE(world.AreWithin(a, b, 0.15f));
    EXPECT_FALSE(world.AreWithin(a, b, 0.05f));
    world.SetBodyTransform(b, Vec3d(0.9f, 0.0f, 0.0f), Quatf::Identity());
    EXPECT_TRUE(world.AreWithin(a, b, 0.0f)) << "they overlap";
    world.RemoveBody(b);
    EXPECT_FALSE(world.AreWithin(a, b, 100.0f));
}

TEST(BodyDistance, LocalBoundsAreTheShapesOwn)
{
    PhysicsWorld world;
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 1.0f, 0.25f));
    box.Position = Vec3d(7.0f, 0.0f, 0.0f);
    box.Rotation = Quatf::FromAxisAngle(Vec3d::Up(), 1.0f);
    const Aabb3d bounds = world.GetLocalBounds(world.AddBody(box));
    EXPECT_LT((bounds.Center()).Magnitude(), 1.0e-5f);
    EXPECT_LT((bounds.HalfExtent() - Vec3d(0.5f, 1.0f, 0.25f)).Magnitude(), 1.0e-5f);
}
