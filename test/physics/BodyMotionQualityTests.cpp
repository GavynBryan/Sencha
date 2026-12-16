#include <gtest/gtest.h>

#include <physics/PhysicsWorld.h>

namespace
{
constexpr float kDt = 1.0f / 60.0f;
// 240 m/s covers 4 m a step at 60 Hz, a hundred times the wall's 4 cm.
constexpr float kShotSpeed = 240.0f;

struct Range
{
    PhysicsWorld World;
    PhysicsBodyId Wall;

    Range()
    {
        BodyDesc wall;
        wall.Shape = CollisionShape::MakeBox(Vec3d(0.02f, 2.0f, 2.0f));
        wall.Motion = BodyMotion::Static;
        wall.Layer = CollisionLayer::Static;
        Wall = World.AddBody(wall);
    }

    PhysicsBodyId Fire(BodyMotionQuality quality)
    {
        BodyDesc shot;
        shot.Shape = CollisionShape::MakeSphere(0.05f);
        shot.Position = Vec3d(-1.0f, 0.0f, 0.0f);
        shot.Motion = BodyMotion::Dynamic;
        shot.Layer = CollisionLayer::Moving;
        shot.GravityScale = 0.0f;
        shot.MotionQuality = quality;
        const PhysicsBodyId body = World.AddBody(shot);
        World.SetLinearVelocity(body, Vec3d(kShotSpeed, 0.0f, 0.0f));
        return body;
    }

    float XAfterFlight(PhysicsBodyId body)
    {
        for (int step = 0; step < 10; ++step)
            World.Step(kDt);
        return World.GetBodyTransform(body).Position.X;
    }
};
} // namespace

TEST(BodyMotionQuality, ADiscreteShotPassesThroughAThinWall)
{
    Range range;
    const PhysicsBodyId shot = range.Fire(BodyMotionQuality::Discrete);
    EXPECT_EQ(range.World.GetMotionQuality(shot), BodyMotionQuality::Discrete);
    EXPECT_GT(range.XAfterFlight(shot), 10.0f) << "the fast shot did not tunnel, so the swept test proves nothing";
}

TEST(BodyMotionQuality, ASweptShotStopsAtAThinWall)
{
    Range range;
    const PhysicsBodyId shot = range.Fire(BodyMotionQuality::Swept);
    EXPECT_EQ(range.World.GetMotionQuality(shot), BodyMotionQuality::Swept);
    EXPECT_LT(range.XAfterFlight(shot), 0.0f) << "the swept shot passed through the wall";
}

TEST(BodyMotionQuality, ABodyMadeDiscreteCanBeSweptLater)
{
    Range range;
    const PhysicsBodyId shot = range.Fire(BodyMotionQuality::Discrete);
    range.World.SetMotionQuality(shot, BodyMotionQuality::Swept);
    EXPECT_EQ(range.World.GetMotionQuality(shot), BodyMotionQuality::Swept);
    EXPECT_LT(range.XAfterFlight(shot), 0.0f) << "the quality set after creation did not take";
}

TEST(BodyMotionQuality, AStaticBodyKeepsNoMotionQuality)
{
    Range range;
    range.World.SetMotionQuality(range.Wall, BodyMotionQuality::Swept);
    EXPECT_EQ(range.World.GetMotionQuality(range.Wall), BodyMotionQuality::Discrete);
}
