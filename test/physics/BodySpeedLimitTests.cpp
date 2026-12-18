#include <gtest/gtest.h>

#include <physics/PhysicsWorld.h>

namespace
{
    constexpr float kDt = 1.0f / 60.0f;
    constexpr float kLimit = 8.0f;

    PhysicsBodyId Limited(PhysicsWorld& world, float gravityScale)
    {
        BodyDesc ball;
        ball.Shape = CollisionShape::MakeSphere(0.5f);
        ball.Motion = BodyMotion::Dynamic;
        ball.Layer = CollisionLayer::Moving;
        ball.GravityScale = gravityScale;
        ball.LinearDamping = 0.0f;
        ball.MaxSpeed = kLimit;
        return world.AddBody(ball);
    }
}

TEST(BodySpeedLimit, AFallingBodyStopsGainingSpeedAtIt)
{
    PhysicsWorld world;
    const PhysicsBodyId ball = Limited(world, 1.0f);
    for (int step = 0; step < 120; ++step)
    {
        world.Step(kDt);
        ASSERT_LE(world.GetLinearVelocity(ball).Magnitude(), kLimit + 1e-3f) << "step " << step;
    }
    EXPECT_NEAR(world.GetLinearVelocity(ball).Y, -kLimit, 1e-3f);
}

// The limit is on the whole speed, so a fast diagonal keeps its direction.
TEST(BodySpeedLimit, AThrownBodyIsHeldToItInItsOwnDirection)
{
    PhysicsWorld world;
    const PhysicsBodyId set = Limited(world, 0.0f);
    const PhysicsBodyId struck = Limited(world, 0.0f);
    world.SetLinearVelocity(set, Vec3d(30.0f, 0.0f, 40.0f));
    world.ApplyImpulse(struck, Vec3d(30.0f, 0.0f, 40.0f) * world.GetMassProperties(struck).Mass);
    world.Step(kDt);
    for (const PhysicsBodyId body : { set, struck })
    {
        const Vec3d velocity = world.GetLinearVelocity(body);
        EXPECT_NEAR(velocity.X, kLimit * 0.6f, 1e-2f);
        EXPECT_NEAR(velocity.Z, kLimit * 0.8f, 1e-2f);
    }
}

TEST(BodySpeedLimit, ANegativeLimitHoldsTheBodyStill)
{
    PhysicsWorld world;
    BodyDesc ball;
    ball.Shape = CollisionShape::MakeSphere(0.5f);
    ball.Motion = BodyMotion::Dynamic;
    ball.Layer = CollisionLayer::Moving;
    ball.MaxSpeed = -1.0f;
    const PhysicsBodyId body = world.AddBody(ball);
    world.Step(kDt);
    EXPECT_FLOAT_EQ(world.GetLinearVelocity(body).Magnitude(), 0.0f);
}
