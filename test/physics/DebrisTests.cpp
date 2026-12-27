// Dynamic bodies that each machine simulates for itself (docs/physics/rigid-bodies.md, "Debris").

#include "ClientScene.h"
#include "LinkedBoxes.h"

#include <physics/PhysicsQueries.h>

#include <gtest/gtest.h>

namespace
{
constexpr float kHalf = 0.25f;
constexpr float kSettled = 0.03f;

void MakeDebris(World& world, EntityId body)
{
    world.TryGet<RigidBody>(body)->SimulatedBy = BodySimulator::EachMachine;
}

EntityId Debris(CarryScene& scene, const Vec3d& position, float mass = 10.0f)
{
    const EntityId debris = scene.Box(position, mass, kHalf);
    MakeDebris(scene.Entities(), debris);
    return debris;
}

float HeightOf(CarryScene& scene, EntityId body)
{
    return scene.PoseOf(body).Position.Y;
}
} // namespace

TEST(Debris, LiesOnTheLevelAndOnOtherDebris)
{
    CarryScene scene;
    const EntityId lower = Debris(scene, Vec3d(0.0f, 0.3f, 0.0f));
    const EntityId upper = Debris(scene, Vec3d(0.0f, 0.9f, 0.0f));
    scene.Tick(120);
    EXPECT_NEAR(HeightOf(scene, lower), kHalf, kSettled);
    EXPECT_NEAR(HeightOf(scene, upper), 3.0f * kHalf, kSettled);
}

TEST(Debris, RidesAPlatformAsACrateDoes)
{
    CarryScene scene;
    const EntityId lift =
        scene.Solid(CarryScene::At(Vec3d(0.0f, 0.2f, 0.0f)), Vec3d(2.0f, 0.2f, 2.0f), BodyMotion::Kinematic);
    const EntityId debris = Debris(scene, Vec3d(-1.0f, 0.7f, 0.0f));
    const EntityId crate = scene.Box(Vec3d(1.0f, 0.7f, 0.0f), 10.0f, kHalf);
    scene.Tick(60);
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Entities().TryGet<LocalTransform>(lift)->Value.Position.Y += 1.0f * CarryScene::kDt;
        scene.Tick();
        ASSERT_NEAR(HeightOf(scene, debris), HeightOf(scene, crate), 1.0e-4f) << tick;
    }
    scene.Tick(30);
    EXPECT_NEAR(HeightOf(scene, debris), 1.4f + kHalf, kSettled);
}

// On the machine that simulates everything as well, or what counts would go another way there than where it is seen.
TEST(Debris, NeitherStopsACharacterNorMovesASharedBody)
{
    CarryScene scene;
    const EntityId walker = scene.Character(Vec3d(-2.0f, 0.0f, 0.0f));
    const EntityId inTheWay = Debris(scene, Vec3d(-1.0f, 0.3f, 0.0f), 500.0f);
    const EntityId crate = scene.Box(Vec3d(4.0f, kHalf, 0.0f), 1.0f, kHalf);
    scene.Tick(30);
    const Vec3d crateBefore = scene.PoseOf(crate).Position;
    const EntityId onto = Debris(scene, Vec3d(4.1f, 1.5f, 0.0f), 500.0f);
    const Vec3d debrisBefore = scene.PoseOf(inTheWay).Position;

    scene.Walk(walker, Vec3d(2.0f, 0.0f, 0.0f));
    scene.Tick(90);
    EXPECT_NEAR(scene.Feet(walker).X, 1.0f, 0.1f) << "walked straight through";
    EXPECT_LT((scene.PoseOf(inTheWay).Position - debrisBefore).Magnitude(), 1.0e-3f);
    EXPECT_LT((scene.PoseOf(crate).Position - crateBefore).Magnitude(), 1.0e-3f);
    EXPECT_NEAR(HeightOf(scene, onto), kHalf, kSettled) << "it fell through the crate";
}

// The crate waits to be told where it goes. The debris does not, and treats the crate as it does on every machine.
TEST(Debris, FallsOnAClientByItself)
{
    ClientScene scene;
    const EntityId crate = scene.Box(Vec3d(0.0f, 1.0f, 0.0f), 10.0f, kHalf);
    const EntityId debris = Debris(scene, Vec3d(0.0f, 2.0f, 0.0f));
    scene.Tick(120);
    EXPECT_TRUE(scene.Simulation().IsFollowed(scene.BodyOf(crate)));
    EXPECT_FALSE(scene.Simulation().IsFollowed(scene.BodyOf(debris)));
    EXPECT_EQ(HeightOf(scene, crate), 1.0f);
    EXPECT_NEAR(HeightOf(scene, debris), kHalf, kSettled);
    EXPECT_NEAR(scene.Reader().TryGet<LocalTransform>(debris)->Value.Position.Y, kHalf, kSettled) << "and is drawn there";
}

TEST(Debris, NoQueryHearsOfItUnlessItAsks)
{
    CarryScene scene;
    const EntityId debris = Debris(scene, Vec3d(0.0f, 0.3f, 0.0f));
    scene.Tick(60);
    const PhysicsQueries queries(scene.Simulation());
    const auto struck = [&](CollisionFilter asking) {
        return queries.Raycast(Vec3d(0.0f, 3.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 5.0f, { .Collision = asking }).Entity;
    };
    EXPECT_EQ(struck(kAnyQuery), scene.Floor);
    EXPECT_EQ(struck(kShotQuery), scene.Floor);
    EXPECT_EQ(struck(kSightQuery), scene.Floor);
    EXPECT_EQ(struck(kDebrisCollision), debris);
}

TEST(Debris, CannotBeCarried)
{
    CarryScene scene;
    const EntityId carrier = scene.Character(Vec3d::Zero());
    const EntityId debris = Debris(scene, Vec3d(0.0f, kHalf, -1.6f));
    scene.Tick(5);
    EXPECT_TRUE(Refused(scene.Take(carrier, debris), CarryRefusal::IsDebris));
}

TEST(Debris, HangsFromTheLevelAndFromOtherDebrisOnAClientToo)
{
    ClientScene scene;
    const EntityId upper = Debris(scene, Vec3d(0.0f, 5.0f, 0.0f));
    const EntityId lower = Debris(scene, Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId hook = scene.Join({ .Kind = JointKind::Ball, .B = scene.Named(upper) },
                                     ClientScene::At(Vec3d(0.0f, 5.5f, 0.0f)));
    const EntityId link = scene.Join({ .Kind = JointKind::Ball, .A = scene.Named(upper), .B = scene.Named(lower) },
                                     ClientScene::At(Vec3d(0.0f, 4.5f, 0.0f)));
    scene.Tick(60);
    EXPECT_TRUE(scene.IsMade(hook));
    EXPECT_TRUE(scene.IsMade(link));
    EXPECT_NEAR(HeightOf(scene, lower), 4.0f, kSettled);
}

TEST(Debris, IsNotTiedToASharedBody)
{
    CarryScene scene;
    const EntityId crate = scene.Box(Vec3d(0.0f, 2.0f, 0.0f), 10.0f, kHalf);
    const EntityId debris = Debris(scene, Vec3d(0.0f, 1.0f, 0.0f));
    const EntityId joint = scene.Join({ .Kind = JointKind::Ball, .A = scene.Named(crate), .B = scene.Named(debris) },
                                      CarryScene::At(Vec3d(0.0f, 1.5f, 0.0f)));
    scene.Tick(5);
    EXPECT_EQ(scene.Joints().FaultOf(joint), JointFault::Debris);
    EXPECT_EQ(scene.Lines.Errors().size(), 1u);

    MakeDebris(scene.Entities(), crate);
    scene.Tick(5);
    EXPECT_TRUE(scene.IsMade(joint)) << "both are each machine's own now";
}

// A game may want more of its debris than the default: to lie on crates, and be shot.
TEST(Debris, ABodyMadeInCodeSaysItselfWhatItMeets)
{
    CarryScene scene;
    const EntityId crate = scene.Box(Vec3d(0.0f, kHalf, 0.0f), 50.0f, kHalf);
    scene.Tick(5);
    BodyDesc desc;
    desc.Shape = CollisionShape::MakeBox(Vec3d(kHalf, kHalf, kHalf));
    desc.Position = Vec3d(0.0f, 1.0f, 0.0f);
    desc.Motion = BodyMotion::Dynamic;
    desc.Layer = CollisionLayer::Moving;
    desc.Collision = CollisionFilter{ .Is = CollisionChannels::Debris,
                                      .Meets = kDebrisCollision.Meets | CollisionChannels::Prop | CollisionChannels::Shot };
    const PhysicsBodyId limb = scene.Simulation().AddBody(desc);
    scene.Tick(120);
    EXPECT_NEAR(scene.Simulation().GetBodyTransform(limb).Position.Y, 3.0f * kHalf, kSettled);
    EXPECT_NEAR(HeightOf(scene, crate), kHalf, kSettled);
    const PhysicsQueryFilter shot{ .Collision = kShotQuery };
    const RaycastHit hit =
        PhysicsQueries(scene.Simulation()).Raycast(Vec3d(0.0f, 3.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 5.0f, shot);
    EXPECT_NEAR(hit.Point.Y, 4.0f * kHalf, kSettled);
}

TEST(Debris, GoesThroughAPortalOnAClient)
{
    using namespace LinkCrossingTest;
    LinkedBoxes rooms(WallsTurned(90.0f));
    World& world = rooms.Runtime.Entities();
    world.SetResource(SimulationAuthority{ .Authoritative = false });
    const EntityId debris = rooms.Add({ .At = Vec3d(0.0f, 0.0f, -0.6f), .Velocity = Vec3d(0.0f, 0.0f, 2.0f) });
    MakeDebris(world, debris);
    rooms.Step(60);
    EXPECT_EQ(rooms.Crossings(debris), 1u);
}
