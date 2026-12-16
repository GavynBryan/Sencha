#include "ContactScene.h"

#include <gtest/gtest.h>

#include <physics/CollisionShapeCache.h>

#include <cmath>

using namespace ContactScene;

TEST(BodyContactPredicate, RejectingLetsABodyThroughAndReportsNothing)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId ghost = world.AddBody(Crate(Vec3d(0.0f, 1.0f, 0.0f), EntityId{ 2, 1 }));
    const PhysicsBodyId solid = world.AddBody(Crate(Vec3d(5.0f, 1.0f, 0.0f), EntityId{ 3, 1 }));
    world.SetContactPredicate([](const BodyContact& contact) { return contact.SecondEntity != EntityId{ 2, 1 }; });

    for (const ContactEvent& event : StepEvents(world, 90))
        EXPECT_EQ(event.Contact.SecondEntity, (EntityId{ 3, 1 }));
    EXPECT_LT(world.GetBodyTransform(ghost).Position.Y, -3.0f);
    EXPECT_NEAR(world.GetBodyTransform(solid).Position.Y, 0.5f, 0.03f);

    world.SetContactPredicate({});
    world.TeleportBody(ghost, Vec3d(0.0f, 1.0f, 0.0f), Quatf::Identity());
    world.SetLinearVelocity(ghost, Vec3d::Zero());
    (void)StepEvents(world, 90);
    EXPECT_NEAR(world.GetBodyTransform(ghost).Position.Y, 0.5f, 0.03f) << "with none, every contact is solid";
}

// One static mesh, so one pair of bodies. An answer must not stand for the whole pair
// whichever surface the backend asks about first.
TEST(BodyContactPredicate, OneSurfaceOfABodyCanBeRejectedAndAnotherAccepted)
{
    const auto slide = [](float gravityScale, const ContactPredicate& predicate) {
        CollisionShapeCache shapes;
        PhysicsWorld world;
        world.SetShapeCache(&shapes);
        const std::vector<Vec3d> floorAndWall = {
            Vec3d(-20.0f, 0.0f, -5.0f), Vec3d(-20.0f, 0.0f, 5.0f), Vec3d(20.0f, 0.0f, 5.0f),
            Vec3d(-20.0f, 0.0f, -5.0f), Vec3d(20.0f, 0.0f, 5.0f),  Vec3d(20.0f, 0.0f, -5.0f),
            Vec3d(2.0f, 0.0f, -5.0f),   Vec3d(2.0f, 0.0f, 5.0f),   Vec3d(2.0f, 4.0f, 5.0f),
            Vec3d(2.0f, 0.0f, -5.0f),   Vec3d(2.0f, 4.0f, 5.0f),   Vec3d(2.0f, 4.0f, -5.0f),
        };
        BodyDesc mesh = Ground();
        mesh.MeshShape = shapes.BuildMesh(floorAndWall).Shape;
        mesh.Position = Vec3d::Zero();
        mesh.Friction = 0.0f;
        EXPECT_TRUE(world.AddBody(mesh).IsValid());
        BodyDesc desc = Crate(Vec3d(0.0f, 0.5f, 0.0f));
        desc.Friction = 0.0f;
        desc.GravityScale = gravityScale;
        const PhysicsBodyId crate = world.AddBody(desc);
        world.SetContactPredicate(predicate);
        world.SetLinearVelocity(crate, Vec3d(4.0f, 0.0f, 0.0f));
        (void)StepEvents(world, 90);
        return world.GetBodyTransform(crate).Position;
    };

    const Vec3d stopped = slide(1.0f, [](const BodyContact&) { return true; });
    EXPECT_NEAR(stopped.X, 1.5f, 0.1f);
    EXPECT_NEAR(stopped.Y, 0.5f, 0.05f);

    const Vec3d passed = slide(1.0f, [](const BodyContact& contact) { return std::abs(contact.Normal.X) < 0.5f; });
    EXPECT_GT(passed.X, 4.0f) << "through the wall";
    EXPECT_NEAR(passed.Y, 0.5f, 0.05f) << "and still on the floor";

    const Vec3d floorless = slide(0.0f, [](const BodyContact& contact) { return std::abs(contact.Normal.X) > 0.5f; });
    EXPECT_NEAR(floorless.X, 1.5f, 0.1f) << "the wall stands though the floor beside it was turned down";
}

TEST(BodyContactPredicate, ItIsGivenTheLowerEntityFirstWhicheverBodyMoves)
{
    for (const EntityId mover : { EntityId{ 2, 1 }, EntityId{ 8, 1 } })
    {
        const EntityId ground{ 5, 1 };
        const bool moverFirst = mover < ground;
        PhysicsWorld world;
        (void)world.AddBody(Ground(ground));
        (void)world.AddBody(Crate(Vec3d(3.0f, 0.5f, 1.0f), mover));
        std::vector<BodyContact> asked;
        world.SetContactPredicate([&](const BodyContact& contact) {
            asked.push_back(contact);
            return true;
        });
        world.Step(kDt);

        ASSERT_FALSE(asked.empty());
        EXPECT_EQ(asked.front().FirstEntity, moverFirst ? mover : ground);
        EXPECT_EQ(asked.front().SecondEntity, moverFirst ? ground : mover);
        EXPECT_NEAR(asked.front().Normal.Y, moverFirst ? -1.0f : 1.0f, 1e-3f);
        EXPECT_NEAR(asked.front().Normal.Magnitude(), 1.0f, 1e-4f);
        EXPECT_NEAR(asked.front().Point.Y, 0.0f, 0.02f);
        EXPECT_LE(std::abs(asked.front().Point.X - 3.0f), 0.51f) << "in the world, not from a body's centre";
        ASSERT_EQ(world.ContactEvents().size(), 1u);
        EXPECT_EQ(world.ContactEvents().front().Contact.FirstEntity, asked.front().FirstEntity);
        EXPECT_NEAR(world.ContactEvents().front().Contact.Normal.Y, asked.front().Normal.Y, 1e-3f);
    }
}

TEST(BodyContactPredicate, AnAcceptedContactIsAskedAgainOnlyOnceTheBodiesMove)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    bool solid = true;
    int asked = 0;
    world.SetContactPredicate([&](const BodyContact&) {
        ++asked;
        return solid;
    });
    const auto run = [&](int ticks) {
        asked = 0;
        std::vector<ContactEvent> events;
        for (int tick = 0; tick < ticks; ++tick)
        {
            world.WakeBody(crate);
            for (const ContactEvent& event : StepEvents(world, 1))
                events.push_back(event);
        }
        return events;
    };
    (void)run(60);

    solid = false;
    (void)run(60);
    EXPECT_EQ(asked, 0) << "awake and at rest, its accepted contact is reused";
    EXPECT_NEAR(world.GetBodyTransform(crate).Position.Y, 0.5f, 0.03f);

    world.SetLinearVelocity(crate, Vec3d(0.5f, 0.0f, 0.0f));
    const std::vector<ContactEvent> events = run(60);
    EXPECT_GT(asked, 0);
    EXPECT_LT(world.GetBodyTransform(crate).Position.Y, -1.0f);
    EXPECT_EQ(Count(events, ContactTransition::Ended), 1) << "a contact turned down has ended";
}

TEST(BodyContactPredicate, ARejectedPairIsAskedEveryStepItMovesAndNotWhileItIsStill)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    BodyDesc desc = Crate(Vec3d(0.0f, 0.4f, 0.0f));
    desc.GravityScale = 0.0f;
    const PhysicsBodyId crate = world.AddBody(desc);
    int asked = 0;
    world.SetContactPredicate([&](const BodyContact&) {
        ++asked;
        return false;
    });

    (void)StepEvents(world, 1);
    EXPECT_GT(asked, 0);
    asked = 0;
    (void)StepEvents(world, 10);
    ASSERT_TRUE(world.IsBodyActive(crate));
    EXPECT_EQ(asked, 0) << "the answer for a pose is kept with the pose";

    // Contacts are found from the poses a step begins with, so the step that starts it
    // moving still finds it where it was.
    world.SetLinearVelocity(crate, Vec3d(0.5f, 0.0f, 0.0f));
    (void)StepEvents(world, 1);
    for (int tick = 0; tick < 10; ++tick)
    {
        asked = 0;
        (void)StepEvents(world, 1);
        EXPECT_GT(asked, 0) << "step " << tick;
    }
}

TEST(BodyContactPredicate, WakingABodyAsksAgain)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    for (int tick = 0; tick < 600 && world.IsBodyActive(crate); ++tick)
        world.Step(kDt);
    ASSERT_FALSE(world.IsBodyActive(crate));

    world.SetContactPredicate([](const BodyContact&) { return false; });
    (void)StepEvents(world, 30);
    EXPECT_NEAR(world.GetBodyTransform(crate).Position.Y, 0.5f, 0.03f) << "asleep, nothing is asked";
    world.WakeBody(crate);
    (void)StepEvents(world, 60);
    EXPECT_LT(world.GetBodyTransform(crate).Position.Y, -1.0f);
}

TEST(BodyContactPredicate, SensorsAreNotAskedAbout)
{
    PhysicsWorld world;
    BodyDesc sensor = Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(2.0f, 1.0f, 2.0f)),
                            Vec3d::Zero());
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    (void)world.AddBody(sensor);
    (void)world.AddBody(Crate(Vec3d(0.0f, 1.2f, 0.0f)));
    int asked = 0;
    world.SetContactPredicate([&](const BodyContact&) {
        ++asked;
        return true;
    });
    (void)StepEvents(world, 60);
    EXPECT_EQ(asked, 0);
}

TEST(BodyContactPredicate, ItDecidesForASweptBodyToo)
{
    for (const bool solid : { true, false })
    {
        PhysicsWorld world;
        (void)world.AddBody(Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(0.05f, 5.0f, 5.0f)),
                                  Vec3d(3.0f, 0.0f, 0.0f)));
        BodyDesc desc = Crate(Vec3d(1.5f, 0.0f, 0.0f));
        desc.Shape = CollisionShape::MakeSphere(0.1f);
        desc.GravityScale = 0.0f;
        desc.MotionQuality = BodyMotionQuality::Swept;
        const PhysicsBodyId shot = world.AddBody(desc);
        world.SetLinearVelocity(shot, Vec3d(200.0f, 0.0f, 0.0f));
        float askedAt = 0.0f;
        world.SetContactPredicate([&](const BodyContact& contact) {
            askedAt = contact.Point.X;
            return solid;
        });
        const std::vector<ContactEvent> events = StepEvents(world, 3);
        EXPECT_NEAR(askedAt, 2.95f, 0.02f);
        EXPECT_EQ(Count(events, ContactTransition::Began), solid ? 1 : 0);
        EXPECT_EQ(world.GetBodyTransform(shot).Position.X > 3.5f, !solid);
    }
}
