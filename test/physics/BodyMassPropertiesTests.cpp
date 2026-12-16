#include <gtest/gtest.h>

#include <physics/PhysicsWorld.h>

#include <numbers>

namespace
{
// A 6 kg box 2 x 1 x 0.5 m: inertia m/3 (b^2 + c^2) about each axis of half extents a, b, c.
constexpr float kMass = 6.0f;
const Vec3d kHalfExtents(1.0f, 0.5f, 0.25f);
constexpr float kInertiaX = kMass / 3.0f * (0.25f + 0.0625f);
constexpr float kInertiaY = kMass / 3.0f * (1.0f + 0.0625f);
constexpr float kInertiaZ = kMass / 3.0f * (1.0f + 0.25f);

const Quatf kQuarterTurnAboutZ = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), std::numbers::pi_v<float> / 2.0f);

BodyDesc Box(BodyMotion motion, const Vec3d& position, const Quatf& rotation = Quatf::Identity())
{
    BodyDesc desc;
    desc.Shape = CollisionShape::MakeBox(kHalfExtents);
    desc.Position = position;
    desc.Rotation = rotation;
    desc.Motion = motion;
    desc.Layer = motion == BodyMotion::Static ? CollisionLayer::Static : CollisionLayer::Moving;
    desc.Mass = kMass;
    desc.GravityScale = 0.0f;
    return desc;
}

void ExpectNear(const Vec3d& actual, const Vec3d& expected)
{
    EXPECT_NEAR(actual.X, expected.X, 1e-5f);
    EXPECT_NEAR(actual.Y, expected.Y, 1e-5f);
    EXPECT_NEAR(actual.Z, expected.Z, 1e-5f);
}

void ExpectDiagonal(const Mat3d& m, const Vec3d& diagonal)
{
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column)
            EXPECT_NEAR(m[row][column], row == column ? diagonal[row] : 0.0f, 1e-4f)
                << "at row " << row << ", column " << column;
}
} // namespace

TEST(BodyMassProperties, ABoxReportsItsMassAndInertiaAboutItsCentre)
{
    PhysicsWorld world;
    const PhysicsBodyId box = world.AddBody(Box(BodyMotion::Dynamic, Vec3d(3.0f, 2.0f, 1.0f)));

    const BodyMassProperties mass = world.GetMassProperties(box);
    EXPECT_NEAR(mass.Mass, kMass, 1e-4f);
    EXPECT_NEAR(mass.InverseMass, 1.0f / kMass, 1e-6f);
    ExpectNear(mass.CenterOfMass, Vec3d(3.0f, 2.0f, 1.0f));
    ExpectDiagonal(mass.InverseInertia, Vec3d(1.0f / kInertiaX, 1.0f / kInertiaY, 1.0f / kInertiaZ));
}

TEST(BodyMassProperties, ATurnedBodysInverseInertiaIsInWorldSpace)
{
    PhysicsWorld world;
    const PhysicsBodyId box = world.AddBody(Box(BodyMotion::Dynamic, Vec3d::Zero(), kQuarterTurnAboutZ));

    // A quarter turn about Z lays the box's long axis along world Y: X and Y swap.
    const BodyMassProperties mass = world.GetMassProperties(box);
    ExpectDiagonal(mass.InverseInertia, Vec3d(1.0f / kInertiaY, 1.0f / kInertiaX, 1.0f / kInertiaZ));
}

TEST(BodyMassProperties, AnOffsetShapePutsTheCentreOfMassWhereTheShapeIs)
{
    PhysicsWorld world;
    BodyDesc desc = Box(BodyMotion::Dynamic, Vec3d(3.0f, 2.0f, 1.0f), kQuarterTurnAboutZ);
    desc.Shape.Center = Vec3d(1.0f, 0.0f, 0.0f);
    desc.Shape.Orientation = kQuarterTurnAboutZ;
    const PhysicsBodyId box = world.AddBody(desc);

    // The body's quarter turn carries the offset to +Y; the shape's own turn adds a second, so it lies along X.
    const BodyMassProperties mass = world.GetMassProperties(box);
    EXPECT_NEAR(mass.Mass, kMass, 1e-4f);
    ExpectNear(mass.CenterOfMass, Vec3d(3.0f, 3.0f, 1.0f));
    ExpectDiagonal(mass.InverseInertia, Vec3d(1.0f / kInertiaX, 1.0f / kInertiaY, 1.0f / kInertiaZ));
    ExpectNear(world.GetBodyTransform(box).Position, Vec3d(3.0f, 2.0f, 1.0f));
}

TEST(BodyMassProperties, StaticAndKinematicBodiesHaveNoMassToPush)
{
    PhysicsWorld world;
    for (const BodyMotion motion : { BodyMotion::Static, BodyMotion::Kinematic })
    {
        const PhysicsBodyId box = world.AddBody(Box(motion, Vec3d(-2.0f, 1.0f, 0.0f)));
        ASSERT_TRUE(box.IsValid());
        const BodyMassProperties mass = world.GetMassProperties(box);
        EXPECT_EQ(mass.Mass, 0.0f);
        EXPECT_EQ(mass.InverseMass, 0.0f);
        ExpectDiagonal(mass.InverseInertia, Vec3d::Zero());
        ExpectNear(mass.CenterOfMass, Vec3d(-2.0f, 1.0f, 0.0f));
    }
}
