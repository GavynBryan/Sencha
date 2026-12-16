#include <gtest/gtest.h>

#include <physics/PhysicsWorld.h>

namespace
{
constexpr float kDt = 1.0f / 60.0f;

// A 2 kg ball of radius 0.5 m, so its inertia is 2/5 * 2 * 0.25 = 0.2 about every axis.
BodyDesc Ball(BodyMotion motion, const Vec3d& position = Vec3d::Zero())
{
    BodyDesc desc;
    desc.Shape = CollisionShape::MakeSphere(0.5f);
    desc.Position = position;
    desc.Motion = motion;
    desc.Layer = motion == BodyMotion::Static ? CollisionLayer::Static : CollisionLayer::Moving;
    desc.Mass = 2.0f;
    desc.GravityScale = 0.0f;
    desc.LinearDamping = 0.0f;
    desc.AngularDamping = 0.0f;
    return desc;
}

void ExpectNear(const Vec3d& actual, const Vec3d& expected, float tolerance = 1e-4f)
{
    EXPECT_NEAR(actual.X, expected.X, tolerance);
    EXPECT_NEAR(actual.Y, expected.Y, tolerance);
    EXPECT_NEAR(actual.Z, expected.Z, tolerance);
}
} // namespace

TEST(BodyImpulse, AnImpulseAtTheCentreChangesVelocityByImpulseOverMass)
{
    PhysicsWorld world;
    const PhysicsBodyId ball = world.AddBody(Ball(BodyMotion::Dynamic));
    ASSERT_TRUE(ball.IsValid());

    world.ApplyImpulse(ball, Vec3d(4.0f, 0.0f, -2.0f));
    ExpectNear(world.GetLinearVelocity(ball), Vec3d(2.0f, 0.0f, -1.0f));
    ExpectNear(world.GetAngularVelocity(ball), Vec3d::Zero());

    world.Step(kDt);
    ExpectNear(world.GetBodyTransform(ball).Position, Vec3d(2.0f * kDt, 0.0f, -kDt));
}

TEST(BodyImpulse, AnImpulseAtAPointAlsoSpinsTheBodyAboutItsCentreOfMass)
{
    PhysicsWorld world;
    const PhysicsBodyId ball = world.AddBody(Ball(BodyMotion::Dynamic, Vec3d(5.0f, 1.0f, 0.0f)));

    // At (1, 0, 0) from the centre: torque impulse (1, 0, 0) x (0, 0, 1) = (0, -1, 0), over inertia 0.2.
    world.ApplyImpulseAt(ball, Vec3d(0.0f, 0.0f, 1.0f), Vec3d(6.0f, 1.0f, 0.0f));
    ExpectNear(world.GetLinearVelocity(ball), Vec3d(0.0f, 0.0f, 0.5f));
    ExpectNear(world.GetAngularVelocity(ball), Vec3d(0.0f, -5.0f, 0.0f), 1e-3f);
}

TEST(BodyImpulse, AnAngularImpulseSpinsWithoutMoving)
{
    PhysicsWorld world;
    const PhysicsBodyId ball = world.AddBody(Ball(BodyMotion::Dynamic));

    world.ApplyAngularImpulse(ball, Vec3d(0.0f, 0.4f, 0.0f));
    ExpectNear(world.GetAngularVelocity(ball), Vec3d(0.0f, 2.0f, 0.0f), 1e-3f);
    ExpectNear(world.GetLinearVelocity(ball), Vec3d::Zero());
}

TEST(BodyImpulse, EachImpulseWakesASleepingBody)
{
    PhysicsWorld world;
    BodyDesc desc = Ball(BodyMotion::Dynamic);
    desc.StartAsleep = true;

    const PhysicsBodyId centred = world.AddBody(desc);
    const PhysicsBodyId atPoint = world.AddBody(desc);
    const PhysicsBodyId spun = world.AddBody(desc);
    for (const PhysicsBodyId body : { centred, atPoint, spun })
        ASSERT_FALSE(world.IsBodyActive(body));

    world.ApplyImpulse(centred, Vec3d(1.0f, 0.0f, 0.0f));
    world.ApplyImpulseAt(atPoint, Vec3d(1.0f, 0.0f, 0.0f), Vec3d(0.0f, 0.5f, 0.0f));
    world.ApplyAngularImpulse(spun, Vec3d(0.0f, 1.0f, 0.0f));
    EXPECT_TRUE(world.IsBodyActive(centred));
    EXPECT_TRUE(world.IsBodyActive(atPoint));
    EXPECT_TRUE(world.IsBodyActive(spun));
}

TEST(BodyImpulse, StaticAndKinematicBodiesIgnoreImpulses)
{
    PhysicsWorld world;
    const PhysicsBodyId wall = world.AddBody(Ball(BodyMotion::Static, Vec3d(-3.0f, 0.0f, 0.0f)));
    const PhysicsBodyId lift = world.AddBody(Ball(BodyMotion::Kinematic, Vec3d(3.0f, 0.0f, 0.0f)));

    for (const PhysicsBodyId body : { wall, lift })
    {
        const BodyTransform before = world.GetBodyTransform(body);
        world.ApplyImpulse(body, Vec3d(10.0f, 0.0f, 0.0f));
        world.ApplyImpulseAt(body, Vec3d(0.0f, 10.0f, 0.0f), before.Position + Vec3d(0.5f, 0.0f, 0.0f));
        world.ApplyAngularImpulse(body, Vec3d(0.0f, 0.0f, 10.0f));
        world.Step(kDt);
        EXPECT_EQ(world.GetLinearVelocity(body), Vec3d::Zero());
        EXPECT_EQ(world.GetAngularVelocity(body), Vec3d::Zero());
        EXPECT_EQ(world.GetBodyTransform(body).Position, before.Position);
    }
    EXPECT_FALSE(world.IsBodyActive(wall));
}
