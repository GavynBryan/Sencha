#include "ContactScene.h"

#include <gtest/gtest.h>

#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <physics/CharacterMover.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsRegistration.h>
#include <physics/components/Collider.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <world/transform/TransformComponents.h>

#include <cmath>
#include <tuple>

using namespace ContactScene;

namespace
{
std::vector<Vec3d> Quad(const Vec3d& corner, const Vec3d& across, const Vec3d& along)
{
    return { corner, corner + across, corner + across + along, corner, corner + across + along, corner + along };
}

int SettleUntilAsleep(PhysicsWorld& world, PhysicsBodyId body)
{
    int ticks = 0;
    while (world.IsBodyActive(body) && ticks < 600)
    {
        world.Step(kDt);
        ++ticks;
    }
    return ticks;
}
} // namespace

TEST(BodyContactEvents, ADropBeginsOncePersistsAtRestAndEndsWhenTheBodyLeaves)
{
    PhysicsWorld world;
    const PhysicsBodyId ground = world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(3.0f, 1.0f, 0.0f)));

    EXPECT_TRUE(StepEvents(world, 10).empty()) << "still falling";
    const std::vector<ContactEvent> landing = StepEvents(world, 20);
    ASSERT_GE(landing.size(), 2u);
    EXPECT_EQ(landing.front().Transition, ContactTransition::Began);
    EXPECT_EQ(Count(landing, ContactTransition::Began), 1);
    EXPECT_EQ(Count(landing, ContactTransition::Ended), 0);
    EXPECT_EQ(world.ContactEvents().size(), 1u) << "one for the pair, every step it touches";

    const BodyContact& contact = landing.front().Contact;
    EXPECT_EQ(contact.FirstEntity, kGround);
    EXPECT_EQ(contact.SecondEntity, kMover);
    EXPECT_EQ(contact.FirstBody, ground);
    EXPECT_EQ(contact.SecondBody, crate);
    EXPECT_NEAR(contact.Point.X, 3.0f, 0.01f);
    EXPECT_NEAR(contact.Point.Y, 0.0f, 0.03f);
    EXPECT_NEAR(contact.Normal.Y, 1.0f, 1e-3f) << "from the ground, which is first, towards the crate";
    EXPECT_GT(landing.front().EstimatedImpulse, 0.0f);

    world.SetLinearVelocity(crate, Vec3d(0.0f, 5.0f, 0.0f));
    const std::vector<ContactEvent> leaving = StepEvents(world, 10);
    ASSERT_FALSE(leaving.empty());
    EXPECT_EQ(Count(leaving, ContactTransition::Ended), 1);
    EXPECT_EQ(leaving.back().Transition, ContactTransition::Ended) << "and nothing after it";
    EXPECT_EQ(leaving.back().Contact.SecondEntity, kMover);
    EXPECT_EQ(leaving.back().EstimatedImpulse, 0.0f);
}

TEST(BodyContactEvents, EachBounceBeginsAndEnds)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    BodyDesc ball = Crate(Vec3d(0.0f, 3.0f, 0.0f));
    ball.Shape = CollisionShape::MakeSphere(0.5f);
    ball.Restitution = 0.8f;
    (void)world.AddBody(ball);

    const std::vector<ContactEvent> events = StepEvents(world, 180);
    EXPECT_GE(Count(events, ContactTransition::Began), 2);
    bool touching = false;
    for (const ContactEvent& event : events)
    {
        EXPECT_EQ(event.Transition == ContactTransition::Began, !touching) << "a pair begins only when it is apart";
        touching = event.Transition != ContactTransition::Ended;
    }
}

// The backend looks 2 cm ahead of every body, so it finds contacts nothing touches.
TEST(BodyContactEvents, PassingCloseByIsNotTouching)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    BodyDesc desc = Crate(Vec3d(0.0f, 0.51f, 0.0f));
    desc.GravityScale = 0.0f;
    const PhysicsBodyId crate = world.AddBody(desc);
    world.SetLinearVelocity(crate, Vec3d(3.0f, 0.0f, 0.0f));

    EXPECT_TRUE(StepEvents(world, 30).empty());
}

TEST(BodyContactEvents, OnlyAPairWithAReportingBodyIsReported)
{
    PhysicsWorld world;
    const PhysicsBodyId ground = world.AddBody(Ground());
    BodyDesc silent = Crate(Vec3d(0.0f, 0.5f, 0.0f));
    silent.ReportsContacts = false;
    const PhysicsBodyId crate = world.AddBody(silent);
    EXPECT_TRUE(StepEvents(world, 10).empty());

    world.SetReportsContacts(ground, true);
    EXPECT_TRUE(world.ReportsContacts(ground));
    EXPECT_FALSE(world.ReportsContacts(crate));
    EXPECT_EQ(Count(StepEvents(world, 5), ContactTransition::Began), 1) << "either body may be the one that reports";

    world.SetReportsContacts(ground, false);
    const std::vector<ContactEvent> after = StepEvents(world, 5);
    ASSERT_EQ(after.size(), 1u);
    EXPECT_EQ(after.front().Transition, ContactTransition::Ended) << "what it reported is closed, then nothing";

    world.SetReportsContacts(ground, true);
    ASSERT_EQ(Count(StepEvents(world, 5), ContactTransition::Began), 1);
    ASSERT_LT(SettleUntilAsleep(world, crate), 600);
    world.SetReportsContacts(ground, false);
    const std::vector<ContactEvent> asleep = StepEvents(world, 5);
    ASSERT_EQ(asleep.size(), 1u) << "asleep or not";
    EXPECT_EQ(asleep.front().Transition, ContactTransition::Ended);
}

TEST(BodyContactEvents, AReusedBodySlotDoesNotInheritReporting)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId first = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    world.RemoveBody(first);
    BodyDesc silent = Crate(Vec3d(0.0f, 0.5f, 0.0f));
    silent.ReportsContacts = false;
    const PhysicsBodyId second = world.AddBody(silent);

    EXPECT_FALSE(world.ReportsContacts(second));
    EXPECT_TRUE(StepEvents(world, 5).empty());
}

TEST(BodyContactEvents, ManyTrianglesUnderOneBodyAreOneEvent)
{
    CollisionShapeCache shapes;
    PhysicsWorld world;
    world.SetShapeCache(&shapes);
    std::vector<Vec3d> triangles;
    for (int x = -8; x < 8; ++x)
        for (int z = -8; z < 8; ++z)
            for (const Vec3d& corner : Quad(Vec3d(0.2f * x, 0.0f, 0.2f * z), Vec3d(0.0f, 0.0f, 0.2f),
                                            Vec3d(0.2f, 0.0f, 0.0f)))
                triangles.push_back(corner);
    // A wall at x = 1.6 facing the crate.
    for (const Vec3d& corner : Quad(Vec3d(1.6f, 0.0f, -1.6f), Vec3d(0.0f, 0.0f, 3.2f), Vec3d(0.0f, 3.0f, 0.0f)))
        triangles.push_back(corner);
    BodyDesc mesh = Ground();
    mesh.MeshShape = shapes.BuildMesh(triangles).Shape;
    mesh.Position = Vec3d::Zero();
    ASSERT_TRUE(mesh.MeshShape.IsValid());
    (void)world.AddBody(mesh);
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.6f, 0.0f)));

    const std::vector<ContactEvent> landing = StepEvents(world, 30);
    EXPECT_EQ(Count(landing, ContactTransition::Began), 1);
    EXPECT_EQ(world.ContactEvents().size(), 1u);

    world.SetLinearVelocity(crate, Vec3d(8.0f, 0.0f, 0.0f));
    bool struckWall = false;
    for (int tick = 0; tick < 30; ++tick)
    {
        world.Step(kDt);
        ASSERT_EQ(world.ContactEvents().size(), 1u);
        EXPECT_EQ(world.ContactEvents().front().Transition, ContactTransition::Persisted);
        struckWall |= world.ContactEvents().front().Contact.Normal.X < -0.9f;
    }
    EXPECT_TRUE(struckWall) << "striking the wall outweighs standing on the floor for that step";
}

TEST(BodyContactEvents, ATriangleWithItsOwnSourceIsReportedAsThatEntity)
{
    CollisionShapeCache shapes;
    PhysicsWorld world;
    world.SetShapeCache(&shapes);
    const EntityId slab{ 40, 1 };
    const std::vector<Vec3d> triangles = Quad(Vec3d(-5.0f, 0.0f, -5.0f), Vec3d(0.0f, 0.0f, 10.0f),
                                              Vec3d(10.0f, 0.0f, 0.0f));
    const std::vector<TriangleSource> sources(2, TriangleSource{ .Entity = slab });
    BodyDesc mesh = Ground();
    mesh.MeshShape = shapes.BuildMesh(triangles).Shape;
    mesh.Position = Vec3d::Zero();
    mesh.TriangleSources = sources;
    (void)world.AddBody(mesh);
    (void)world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));

    const std::vector<ContactEvent> events = StepEvents(world, 1);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events.front().Contact.SecondEntity, slab);
    EXPECT_EQ(events.front().Contact.FirstEntity, kMover);
    EXPECT_LT(events.front().Contact.Normal.Y, -0.9f) << "the crate is first now, so down towards the slab";
}

TEST(BodyContactEvents, TheirOrderDoesNotDependOnTheOrderBodiesWereMadeIn)
{
    using Seen = std::tuple<EntityId, EntityId, ContactTransition>;
    const auto trace = [](bool reversed) {
        PhysicsWorld world;
        std::vector<BodyDesc> descs{ Ground(EntityId{ 5, 1 }) };
        for (std::uint32_t i = 0; i < 9; ++i)
            descs.push_back(Crate(Vec3d(2.0f * static_cast<float>(i), 0.6f + 0.1f * static_cast<float>(i % 4), 0.0f),
                                  EntityId{ i < 5 ? i : i + 1, 1 }));
        if (reversed)
            std::ranges::reverse(descs);
        for (const BodyDesc& desc : descs)
            EXPECT_TRUE(world.AddBody(desc).IsValid());
        std::vector<Seen> seen;
        for (int tick = 0; tick < 40; ++tick)
        {
            world.Step(kDt);
            for (const ContactEvent& event : world.ContactEvents())
                seen.emplace_back(event.Contact.FirstEntity, event.Contact.SecondEntity, event.Transition);
        }
        return seen;
    };
    const std::vector<Seen> forward = trace(false);
    ASSERT_GT(forward.size(), 9u * 10u);
    EXPECT_EQ(forward, trace(true));
}

TEST(BodyContactEvents, SleepIsNotAnEndingAndWakingIsNotABeginning)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    std::vector<ContactEvent> events;
    for (int tick = 0; tick < 600 && world.IsBodyActive(crate); ++tick)
        for (const ContactEvent& event : StepEvents(world, 1))
            events.push_back(event);
    ASSERT_FALSE(world.IsBodyActive(crate));
    EXPECT_EQ(Count(events, ContactTransition::Began), 1);
    EXPECT_EQ(Count(events, ContactTransition::Ended), 0);

    EXPECT_TRUE(StepEvents(world, 30).empty()) << "a sleeping pair is silent";

    // Something else awake keeps the backend stepping while the crate sleeps.
    BodyDesc other = Crate(Vec3d(20.0f, 50.0f, 0.0f), EntityId{ 9, 1 });
    other.ReportsContacts = false;
    (void)world.AddBody(other);
    EXPECT_TRUE(StepEvents(world, 30).empty());
    ASSERT_FALSE(world.IsBodyActive(crate));

    world.WakeBody(crate);
    const std::vector<ContactEvent> woken = StepEvents(world, 5);
    EXPECT_EQ(Count(woken, ContactTransition::Persisted), 5);
    EXPECT_EQ(woken.size(), 5u);

    world.TeleportBody(crate, Vec3d(0.0f, 10.0f, 0.0f), Quatf::Identity());
    EXPECT_EQ(Count(StepEvents(world, 5), ContactTransition::Ended), 1) << "still known to touch after all that";
}

TEST(BodyContactEvents, ARemovedBodysContactEndsWithItsEntityAwakeOrAsleep)
{
    for (const bool asleep : { false, true })
    {
        SCOPED_TRACE(asleep ? "asleep" : "awake");
        PhysicsWorld world;
        (void)world.AddBody(Ground());
        const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
        ASSERT_EQ(StepEvents(world, 5).size(), 5u);
        if (asleep)
        {
            ASSERT_LT(SettleUntilAsleep(world, crate), 600);
        }

        world.RemoveBody(crate);
        const std::vector<ContactEvent> events = StepEvents(world, 5);
        ASSERT_EQ(events.size(), 1u);
        EXPECT_EQ(events.front().Transition, ContactTransition::Ended);
        EXPECT_EQ(events.front().Contact.SecondEntity, kMover);
        EXPECT_EQ(events.front().Contact.SecondBody, crate);
    }
}

TEST(BodyContactEvents, RemovingTheFloorEndsWhatStoodOnIt)
{
    PhysicsWorld world;
    const PhysicsBodyId ground = world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    (void)StepEvents(world, 1);
    ASSERT_LT(SettleUntilAsleep(world, crate), 600);

    world.RemoveBody(ground);
    const std::vector<ContactEvent> events = StepEvents(world, 5);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events.front().Transition, ContactTransition::Ended);
}

TEST(BodyContactEvents, ATeleportEndsAContactOnlyWhenItTakesTheBodyOff)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    ASSERT_EQ(StepEvents(world, 5).size(), 5u);

    world.TeleportBody(crate, Vec3d(10.0f, 0.5f, 0.0f), Quatf::Identity());
    const std::vector<ContactEvent> along = StepEvents(world, 3);
    EXPECT_EQ(Count(along, ContactTransition::Persisted), 3) << "the same two bodies still touch";
    EXPECT_NEAR(along.front().Contact.Point.X, 10.0f, 0.01f);

    world.TeleportBody(crate, Vec3d(10.0f, 20.0f, 0.0f), Quatf::Identity());
    const std::vector<ContactEvent> away = StepEvents(world, 3);
    ASSERT_EQ(away.size(), 1u);
    EXPECT_EQ(away.front().Transition, ContactTransition::Ended);
}

TEST(BodyContactEvents, AnEvictedPartitionsContactsEndAndBeginAgainWhenItReturns)
{
    World entities;
    RegisterPhysicsComponents(entities);
    entities.RegisterComponent<LocalTransform>();
    const StoragePartitionId zone{ 1 };
    StoragePartitionSet everywhere;
    everywhere.Add(StoragePartitionId::Default());
    everywhere.Add(zone);
    const auto spawn = [&](StoragePartitionId partition, const Vec3d& position, const Vec3d& halfExtents) {
        const EntityId entity = entities.CreateEntity(partition);
        LocalTransform transform;
        transform.Value.Position = position;
        entities.AddComponent<LocalTransform>(entity, transform);
        entities.AddComponent<Collider>(entity, Collider{ .Shape = CollisionShape::MakeBox(halfExtents) });
        return entity;
    };
    const EntityId ground = spawn(StoragePartitionId::Default(), Vec3d(0.0f, -0.5f, 0.0f), Vec3d(5.0f, 0.5f, 5.0f));
    const EntityId crate = spawn(zone, Vec3d(0.0f, 0.5f, 0.0f), Vec3d(0.5f, 0.5f, 0.5f));
    entities.AddComponent<RigidBody>(crate, RigidBody{ .Motion = BodyMotion::Dynamic });

    PhysicsWorld world;
    RigidBodyBinding binding(world);
    binding.SyncToPhysics(entities, everywhere, kDt);
    const auto bodyOf = [&](EntityId entity) { return entities.TryGet<PhysicsBodyLink>(entity)->Body; };
    world.SetReportsContacts(bodyOf(crate), true);
    ASSERT_EQ(Count(StepEvents(world, 3), ContactTransition::Began), 1);
    binding.SyncFromPhysics(entities, everywhere);

    binding.EvictPartition(entities, zone);
    const std::vector<ContactEvent> evicted = StepEvents(world, 3);
    ASSERT_EQ(evicted.size(), 1u);
    EXPECT_EQ(evicted.front().Transition, ContactTransition::Ended);
    EXPECT_EQ(evicted.front().Contact.FirstEntity, ground);
    EXPECT_EQ(evicted.front().Contact.SecondEntity, crate);

    binding.SyncToPhysics(entities, everywhere, kDt);
    EXPECT_FALSE(world.ReportsContacts(bodyOf(crate))) << "a body built again starts silent";
    world.SetReportsContacts(bodyOf(crate), true);
    EXPECT_EQ(Count(StepEvents(world, 3), ContactTransition::Began), 1);
}

TEST(BodyContactEvents, SensorsAreNeverReported)
{
    PhysicsWorld world;
    BodyDesc sensor = Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(2.0f, 1.0f, 2.0f)),
                            Vec3d::Zero());
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    sensor.ReportsContacts = true;
    (void)world.AddBody(sensor);
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 2.0f, 0.0f)));

    EXPECT_TRUE(StepEvents(world, 90).empty());
    EXPECT_LT(world.GetBodyTransform(crate).Position.Y, -2.0f) << "it fell through the sensor";
}

// A character meets bodies through its own sweep; the solver never pairs the two.
TEST(BodyContactEvents, ACharacterStandingOnAReportingBodyIsNotReported)
{
    PhysicsWorld world;
    BodyDesc ground = Ground();
    ground.ReportsContacts = true;
    (void)world.AddBody(ground);
    CharacterMoverConfig config;
    config.Radius = 0.3f;
    config.Height = 1.8f;
    CharacterMover mover(world, config, Vec3d(0.0f, 1.0f, 0.0f));
    BodyDesc thrown = Crate(Vec3d(3.0f, 1.2f, 0.0f));
    thrown.GravityScale = 0.0f;
    world.SetLinearVelocity(world.AddBody(thrown), Vec3d(-6.0f, 0.0f, 0.0f));

    for (int tick = 0; tick < 60; ++tick)
    {
        CharacterMoveRequest request;
        request.Velocity = Vec3d(0.0f, -1.0f, 0.0f);
        request.Gravity = Vec3d(0.0f, -9.81f, 0.0f);
        request.DeltaSeconds = kDt;
        (void)mover.Move(request);
        world.Step(kDt);
        EXPECT_TRUE(world.ContactEvents().empty());
    }
}

TEST(BodyContactEvents, SeveralCollisionStepsStillReportAPairOnce)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    (void)world.AddBody(Crate(Vec3d(0.0f, 0.7f, 0.0f)));

    int began = 0;
    for (int tick = 0; tick < 30; ++tick)
    {
        world.Step(kDt, 4);
        ASSERT_LE(world.ContactEvents().size(), 1u);
        for (const ContactEvent& event : world.ContactEvents())
            began += event.Transition == ContactTransition::Began ? 1 : 0;
    }
    EXPECT_EQ(began, 1);
}

TEST(BodyContactEvents, AStepOfNoTimeReportsNothingAndEndsNothing)
{
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    (void)world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f)));
    ASSERT_EQ(StepEvents(world, 3).size(), 3u);

    world.Step(0.0f);
    EXPECT_TRUE(world.ContactEvents().empty());
    const std::vector<ContactEvent> after = StepEvents(world, 3);
    EXPECT_EQ(Count(after, ContactTransition::Persisted), 3);
}

TEST(BodyContactEvents, BodiesWithoutAnEntityAreNamedByTheirBodies)
{
    PhysicsWorld world;
    const PhysicsBodyId ground = world.AddBody(Ground(EntityId{}));
    const PhysicsBodyId crate = world.AddBody(Crate(Vec3d(0.0f, 0.5f, 0.0f), EntityId{}));

    const std::vector<ContactEvent> events = StepEvents(world, 1);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_FALSE(events.front().Contact.FirstEntity.IsValid());
    EXPECT_FALSE(events.front().Contact.SecondEntity.IsValid());
    EXPECT_EQ(events.front().Contact.FirstBody, ground);
    EXPECT_EQ(events.front().Contact.SecondBody, crate);
    EXPECT_NEAR(events.front().Contact.Normal.Y, 1.0f, 1e-3f);
}
