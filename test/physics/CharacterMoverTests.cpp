// CharacterMover (Jolt CharacterVirtual behind a PIMPL): move-and-slide against
// primitive static geometry. No Jolt headers here; the firewall holds.

#include <gtest/gtest.h>

#include <physics/CharacterMover.h>
#include <physics/PhysicsWorld.h>

#include <cmath>

namespace
{
constexpr float kFixedDt = 1.0f / 60.0f;
const Vec3d kGravity(0.0f, -9.81f, 0.0f);

void AddStaticBox(PhysicsWorld& world, const Vec3d& center, const Vec3d& halfExtents)
{
    BodyDesc box;
    box.Shape = CollisionShape::MakeBox(halfExtents);
    box.Position = center;
    box.Motion = BodyMotion::Static;
    box.Layer = CollisionLayer::Static;
    (void)world.AddBody(box);
}

CharacterMoverConfig MakeConfig()
{
    CharacterMoverConfig config;
    config.Radius = 0.3f;
    config.Height = 1.8f; // half height 0.9
    return config;
}

// Stands in for the locomotion system: integrate gravity, hold the achieved
// vertical velocity between ticks, and cancel it while standing. The motor
// itself carries no velocity and integrates nothing.
CharacterMoveResult Advance(CharacterMover& mover,
                            Vec3d& velocity,
                            const Vec3d& planar,
                            CharacterSupportKind support)
{
    float up = static_cast<float>(velocity.Y);
    if (support == CharacterSupportKind::Stable && up < 0.0f)
        up = 0.0f;
    up += static_cast<float>(kGravity.Y) * kFixedDt;

    CharacterMoveRequest request(kGravity, Vec3d::Up());
    request.Velocity = Vec3d(planar.X, up, planar.Z);
    request.DeltaSeconds = kFixedDt;

    const CharacterMoveResult result = mover.Move(request);
    velocity = result.Velocity;
    return result;
}
} // namespace

TEST(CharacterMover, FallsAndLandsOnFloor)
{
    PhysicsWorld world;
    AddStaticBox(world, Vec3d(0.0f, 0.0f, 0.0f), Vec3d(50.0f, 0.5f, 50.0f)); // top at y = 0.5

    CharacterMover mover(world, MakeConfig(), Vec3d(0.0f, 5.0f, 0.0f));
    Vec3d velocity = Vec3d::Zero();
    CharacterMoveResult result;
    for (int i = 0; i < 240; ++i)
        result = Advance(mover, velocity, Vec3d::Zero(), result.Support.Kind);

    EXPECT_EQ(result.Support.Kind, CharacterSupportKind::Stable);
    // Floor top 0.5 + capsule half height 0.9 = 1.4.
    EXPECT_NEAR(result.Position.Y, 1.4f, 0.05f);
    EXPECT_GT(result.Support.Normal.Y, 0.9f);
}

TEST(CharacterMover, WalksIntoWallAndStops)
{
    PhysicsWorld world;
    AddStaticBox(world, Vec3d(0.0f, 0.0f, 0.0f), Vec3d(50.0f, 0.5f, 50.0f));
    AddStaticBox(world, Vec3d(2.0f, 1.5f, 0.0f), Vec3d(0.5f, 2.0f, 5.0f)); // wall face at x = 1.5

    CharacterMover mover(world, MakeConfig(), Vec3d(0.0f, 1.4f, 0.0f));
    Vec3d velocity = Vec3d::Zero();
    CharacterSupportKind support = CharacterSupportKind::None;
    for (int i = 0; i < 180; ++i)
        support = Advance(mover, velocity, Vec3d(5.0f, 0.0f, 0.0f), support).Support.Kind;

    const float x = mover.GetPosition().X;
    EXPECT_GT(x, 0.5f);  // it advanced
    EXPECT_LT(x, 1.5f);  // but did not pass through the wall (face at 1.5, minus radius)
}

TEST(CharacterMover, UpwardVelocityLeavesGroundAndFallsBack)
{
    PhysicsWorld world;
    AddStaticBox(world, Vec3d(0.0f, 0.0f, 0.0f), Vec3d(50.0f, 0.5f, 50.0f));

    CharacterMover mover(world, MakeConfig(), Vec3d(0.0f, 1.4f, 0.0f));
    Vec3d velocity = Vec3d::Zero();
    CharacterMoveResult result;
    for (int i = 0; i < 30; ++i) // settle on the floor
        result = Advance(mover, velocity, Vec3d::Zero(), result.Support.Kind);
    ASSERT_EQ(result.Support.Kind, CharacterSupportKind::Stable);

    const float restY = result.Position.Y;

    // A jump is an ordinary up-axis velocity in the request, with snapping
    // disabled for the tick that leaves the ground.
    CharacterMoveRequest launch(kGravity, Vec3d::Up());
    launch.Velocity = Vec3d(0.0f, 5.0f, 0.0f);
    launch.DeltaSeconds = kFixedDt;
    launch.AllowGroundSnap = false;
    result = mover.Move(launch);
    velocity = result.Velocity;
    EXPECT_GT(result.Position.Y, restY);

    for (int i = 0; i < 240; ++i) // come back down and settle
        result = Advance(mover, velocity, Vec3d::Zero(), result.Support.Kind);
    EXPECT_EQ(result.Support.Kind, CharacterSupportKind::Stable);
    EXPECT_NEAR(result.Position.Y, restY, 0.05f);
}

TEST(CharacterMover, PassesThroughABodyItsOwnIsExcludedFromAndNoOther)
{
    PhysicsWorld world;
    AddStaticBox(world, Vec3d(0.0f, 0.0f, 0.0f), Vec3d(50.0f, 0.5f, 50.0f));
    BodyDesc crate;
    crate.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f));
    crate.Motion = BodyMotion::Dynamic;
    crate.Layer = CollisionLayer::Moving;
    crate.Mass = 1000.0f;
    const auto walksTo = [&](float z, bool excluded) {
        crate.Position = Vec3d(2.0f, 1.0f, z);
        const PhysicsBodyId body = world.AddBody(crate);
        CharacterMover mover(world, MakeConfig(), Vec3d(0.0f, 1.42f, z));
        EXPECT_TRUE(mover.Body().IsValid());
        if (excluded)
            world.ExcludePair(mover.Body(), body);
        Vec3d velocity = Vec3d::Zero();
        CharacterSupportKind support = CharacterSupportKind::None;
        for (int tick = 0; tick < 120; ++tick)
        {
            support = Advance(mover, velocity, Vec3d(2.0f, 0.0f, 0.0f), support).Support.Kind;
            world.Step(kFixedDt);
        }
        EXPECT_NEAR(world.GetBodyTransform(body).Position.X, 2.0f, 0.1f);
        return mover.GetPosition().X;
    };
    EXPECT_NEAR(walksTo(0.0f, true), 4.0f, 0.1f);
    EXPECT_LT(walksTo(10.0f, false), 1.4f);
}

// A contact on the capsule's side holds nothing up; one on its rounded bottom does.
TEST(CharacterMover, AFallingCapsulePressedIntoAFloorsEdgeFallsPastIt)
{
    for (const float pressing : { 0.5f, 2.0f, 4.5f })
        for (const float edgeAboveCentre : { -0.5f, -0.3f, -0.1f, 0.0f, 0.1f, 0.2f, 0.29f, 0.5f })
        {
            PhysicsWorld world;
            AddStaticBox(world, Vec3d(0.0f, -0.5f, 0.0f), Vec3d(50.0f, 0.5f, 50.0f)); // top at y = 0
            AddStaticBox(world, Vec3d(5.0f, 5.75f, 0.0f), Vec3d(4.0f, 0.25f, 5.0f)); // top at y = 6, edge at x = 1

            CharacterMover mover(world, MakeConfig(), Vec3d(0.69f, 6.0f - edgeAboveCentre, 0.0f));
            Vec3d velocity = Vec3d::Zero();
            CharacterMoveResult result;
            for (int tick = 0; tick < 180; ++tick)
                result = Advance(mover, velocity, Vec3d(pressing, 0.0f, 0.0f), result.Support.Kind);

            EXPECT_NEAR(result.Position.Y, 0.9f, 0.05f)
                << "pressing at " << pressing << " m/s, the edge " << edgeAboveCentre << " m above the centre";
        }
}

TEST(CharacterMover, ACapsuleStandsWithItsRoundedBottomOverAFloorsEdge)
{
    PhysicsWorld world;
    AddStaticBox(world, Vec3d(5.0f, 5.75f, 0.0f), Vec3d(4.0f, 0.25f, 5.0f)); // top at y = 6, edge at x = 1

    CharacterMover mover(world, MakeConfig(), Vec3d(0.9f, 7.2f, 0.0f));
    Vec3d velocity = Vec3d::Zero();
    CharacterMoveResult result;
    for (int tick = 0; tick < 60; ++tick)
        result = Advance(mover, velocity, Vec3d::Zero(), result.Support.Kind);

    EXPECT_EQ(result.Support.Kind, CharacterSupportKind::Stable);
    EXPECT_GT(result.Position.Y, 6.8f);
}

// Support is what is under the capsule. What it brushes beside or above it is not.
TEST(CharacterMover, AWallBesideAnAirborneCapsuleIsNotSupport)
{
    for (const float skin : { 0.0f, 0.005f, 0.02f, 0.05f })
        for (const float height : { 0.6f, 1.8f }) // as short as it is wide, and standing
            for (const float rising : { -4.0f, 0.0f, 4.0f })
            {
                PhysicsWorld world;
                AddStaticBox(world, Vec3d(1.5f, 0.0f, 0.0f), Vec3d(0.5f, 50.0f, 5.0f)); // wall face at x = 1

                CharacterMoverConfig config = MakeConfig();
                config.SkinWidth = skin;
                config.Height = height;
                CharacterMover mover(world, config, Vec3d(0.6f, 0.0f, 0.0f));
                Vec3d velocity(0.0f, rising, 0.0f);
                for (int tick = 0; tick < 60; ++tick)
                {
                    const CharacterMoveResult result =
                        Advance(mover, velocity, Vec3d(4.5f, 0.0f, 0.0f), CharacterSupportKind::None);
                    ASSERT_EQ(result.Support.Kind, CharacterSupportKind::None)
                        << "tick " << tick << ", skin " << skin << ", height " << height << ", rising at " << rising;
                }
                EXPECT_NEAR(mover.GetPosition().X, 0.7f - skin, 0.01f) << "it was not against the wall";
            }
}

TEST(CharacterMover, ACeilingIsNotSupport)
{
    PhysicsWorld world;
    AddStaticBox(world, Vec3d(0.0f, 2.5f, 0.0f), Vec3d(5.0f, 0.5f, 5.0f)); // underside at y = 2

    CharacterMover mover(world, MakeConfig(), Vec3d(0.0f, 1.0f, 0.0f));
    Vec3d velocity(0.0f, 8.0f, 0.0f);
    for (int tick = 0; tick < 30; ++tick)
        ASSERT_EQ(Advance(mover, velocity, Vec3d::Zero(), CharacterSupportKind::None).Support.Kind,
                  CharacterSupportKind::None)
            << "tick " << tick;
}

TEST(CharacterMover, ASlopeTooSteepToStandOnIsSteepSupportAlsoBesideAWall)
{
    for (const bool besideWall : { false, true })
    {
        PhysicsWorld world;
        BodyDesc slope;
        slope.Shape = CollisionShape::MakeBox(Vec3d(50.0f, 0.5f, 50.0f));
        slope.Rotation = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), 1.1f); // 63 degrees
        slope.Motion = BodyMotion::Static;
        slope.Layer = CollisionLayer::Static;
        (void)world.AddBody(slope);
        if (besideWall)
            AddStaticBox(world, Vec3d(0.0f, 0.0f, 1.5f), Vec3d(50.0f, 50.0f, 0.5f)); // wall face at z = 1

        CharacterMover mover(world, MakeConfig(), Vec3d(0.0f, 3.5f, 0.65f));
        Vec3d velocity = Vec3d::Zero();
        CharacterMoveResult result;
        for (int tick = 0; tick < 60; ++tick)
            result = Advance(mover, velocity, Vec3d(0.0f, 0.0f, besideWall ? 2.0f : 0.0f), result.Support.Kind);

        EXPECT_EQ(result.Support.Kind, CharacterSupportKind::Steep) << "beside a wall: " << besideWall;
        EXPECT_NEAR(result.Support.Normal.Y, std::cos(1.1f), 0.05f) << "beside a wall: " << besideWall;
    }
}
