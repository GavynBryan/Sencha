#include <gtest/gtest.h>

#include <physics/PhysicsWorld.h>

#include <algorithm>
#include <numbers>

namespace
{
constexpr float kDt = 1.0f / 60.0f;

void Run(PhysicsWorld& world, int steps)
{
    for (int step = 0; step < steps; ++step)
        world.Step(kDt);
}

// A 20 degree slope whose own friction is 1, so a box's friction alone decides the
// pair's: the square root of the product is under tan 20 = 0.36 for 0.05 and over it for 1.
struct Slope
{
    PhysicsWorld World;
    Quatf Tilt = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), 20.0f * std::numbers::pi_v<float> / 180.0f);

    Slope()
    {
        BodyDesc slope;
        slope.Shape = CollisionShape::MakeBox(Vec3d(10.0f, 0.5f, 5.0f));
        slope.Rotation = Tilt;
        slope.Motion = BodyMotion::Static;
        slope.Layer = CollisionLayer::Static;
        slope.Friction = 1.0f;
        EXPECT_TRUE(World.AddBody(slope).IsValid());
    }

    PhysicsBodyId Box(float friction)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
        box.Position = Tilt.RotateVector(Vec3d(0.0f, 1.0f, 0.0f));
        box.Rotation = Tilt;
        box.Motion = BodyMotion::Dynamic;
        box.Layer = CollisionLayer::Moving;
        box.Friction = friction;
        return World.AddBody(box);
    }

    float SlidAfterTwoSeconds(PhysicsBodyId box)
    {
        const Vec3d start = World.GetBodyTransform(box).Position;
        Run(World, 120);
        return (World.GetBodyTransform(box).Position - start).Magnitude();
    }
};

struct Drop
{
    PhysicsWorld World;

    Drop()
    {
        BodyDesc floor;
        floor.Shape = CollisionShape::MakeBox(Vec3d(10.0f, 0.5f, 10.0f));
        floor.Position = Vec3d(0.0f, -0.5f, 0.0f);
        floor.Motion = BodyMotion::Static;
        floor.Layer = CollisionLayer::Static;
        EXPECT_TRUE(World.AddBody(floor).IsValid());
    }

    PhysicsBodyId Ball(float restitution)
    {
        BodyDesc ball;
        ball.Shape = CollisionShape::MakeSphere(0.25f);
        ball.Position = Vec3d(0.0f, 2.0f, 0.0f);
        ball.Motion = BodyMotion::Dynamic;
        ball.Layer = CollisionLayer::Moving;
        ball.Restitution = restitution;
        return World.AddBody(ball);
    }

    // How high the ball's centre climbs again after it first stops falling.
    float BounceHeight(PhysicsBodyId ball)
    {
        int step = 0;
        for (; step < 240 && World.GetLinearVelocity(ball).Y <= 0.0f; ++step)
            World.Step(kDt);
        float highest = World.GetBodyTransform(ball).Position.Y;
        for (; step < 240; ++step)
        {
            World.Step(kDt);
            highest = std::max(highest, World.GetBodyTransform(ball).Position.Y);
        }
        return highest - 0.25f;
    }
};
} // namespace

TEST(BodySurface, TheDefaultsAreTheBackendsOwn)
{
    const BodyDesc desc;
    EXPECT_EQ(desc.Friction, 0.2f);
    EXPECT_EQ(desc.Restitution, 0.0f);

    Slope slope;
    const PhysicsBodyId box = slope.Box(kDefaultBodyFriction);
    EXPECT_EQ(slope.World.GetFriction(box), 0.2f);
    EXPECT_EQ(slope.World.GetRestitution(box), 0.0f);
}

TEST(BodySurface, ALowFrictionBoxSlidesDownASlopeAHighFrictionOneHolds)
{
    Slope slope;
    const PhysicsBodyId slippery = slope.Box(0.05f);
    EXPECT_GT(slope.SlidAfterTwoSeconds(slippery), 1.0f);

    Slope other;
    const PhysicsBodyId grippy = other.Box(1.0f);
    EXPECT_LT(other.SlidAfterTwoSeconds(grippy), 0.05f);
}

TEST(BodySurface, SetFrictionActsOnALiveBody)
{
    Slope slope;
    const PhysicsBodyId box = slope.Box(0.05f);
    slope.World.SetFriction(box, 1.0f);
    EXPECT_EQ(slope.World.GetFriction(box), 1.0f);
    EXPECT_LT(slope.SlidAfterTwoSeconds(box), 0.05f);
}

TEST(BodySurface, ANegativeFrictionCountsAsZeroRatherThanReachingTheSolver)
{
    Slope slope;
    const PhysicsBodyId made = slope.Box(-1.0f);
    EXPECT_EQ(slope.World.GetFriction(made), 0.0f);
    EXPECT_GT(slope.SlidAfterTwoSeconds(made), 1.0f);

    Slope other;
    const PhysicsBodyId set = other.Box(1.0f);
    other.World.SetFriction(set, -1.0f);
    EXPECT_EQ(other.World.GetFriction(set), 0.0f);
}

TEST(BodySurface, ABallWithoutRestitutionStaysDownOneWithItBounces)
{
    Drop dead;
    EXPECT_LT(dead.BounceHeight(dead.Ball(0.0f)), 0.05f);

    // From 1.75 m, a restitution of 0.8 returns 0.64 of the height: about 1.1 m.
    Drop lively;
    EXPECT_GT(lively.BounceHeight(lively.Ball(0.8f)), 0.8f);
}

TEST(BodySurface, SetRestitutionActsOnALiveBody)
{
    Drop drop;
    const PhysicsBodyId ball = drop.Ball(0.0f);
    drop.World.SetRestitution(ball, 0.8f);
    EXPECT_EQ(drop.World.GetRestitution(ball), 0.8f);
    EXPECT_GT(drop.BounceHeight(ball), 0.8f);
}
