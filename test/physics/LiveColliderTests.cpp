// A Collider or RigidBody written while its body exists: docs/physics/rigid-bodies.md, "Editing a live body".

#include "AuthoredJointScene.h"

#include <physics/CharacterMoverPool.h>
#include <physics/CollisionProfiles.h>
#include <physics/PhysicsQueries.h>
#include <physics/components/CharacterController.h>

#include <gtest/gtest.h>

#include <functional>
#include <ostream>

namespace
{
using Scene = AuthoredJointScene;

const Vec3d kSlab(5.0f, 0.5f, 5.0f);

struct Edit
{
    const char* Name;
    std::function<void(Collider&, RigidBody&)> Write;
    bool KeepsBody;
};

std::ostream& operator<<(std::ostream& out, const Edit& edit)
{
    return out << edit.Name;
}

const Edit kEdits[] = {
    { "Friction", [](Collider& c, RigidBody&) { c.Friction = 0.9f; }, true },
    { "Restitution", [](Collider& c, RigidBody&) { c.Restitution = 0.5f; }, true },
    { "GravityScale", [](Collider&, RigidBody& b) { b.GravityScale = 0.5f; }, true },
    { "MotionQuality", [](Collider&, RigidBody& b) { b.MotionQuality = BodyMotionQuality::Discrete; }, true },
    { "Buoyancy", [](Collider&, RigidBody& b) { b.Buoyancy = 2.0f; }, true },
    { "Shape", [](Collider& c, RigidBody&) { c.Shape = CollisionShape::MakeSphere(0.7f); }, false },
    { "Mass", [](Collider&, RigidBody& b) { b.Mass = 40.0f; }, false },
    { "Damping", [](Collider&, RigidBody& b) { b.LinearDamping = 0.3f; }, false },
    { "MaxSpeed", [](Collider&, RigidBody& b) { b.MaxSpeed = 60.0f; }, false },
};

class LiveBodyEdit : public ::testing::TestWithParam<Edit>
{
};

float HeightOf(Scene& scene, EntityId entity)
{
    return scene.PoseOf(entity).Position.Y;
}
} // namespace

// Whatever is written, it falls on from where it was at the speed it had.
TEST_P(LiveBodyEdit, ActsOnTheNextTickAndTheBodyGoesOnMoving)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 50.0f, 0.0f));
    scene.Tick(30);
    const PhysicsBodyId before = scene.BodyOf(crate);
    const float height = HeightOf(scene, crate);
    const float speed = scene.Simulation().GetLinearVelocity(before).Y;
    ASSERT_LT(speed, -4.0f);

    GetParam().Write(*scene.Entities().TryGet<Collider>(crate), *scene.Entities().TryGet<RigidBody>(crate));
    scene.Tick();

    const PhysicsBodyId after = scene.BodyOf(crate);
    EXPECT_EQ(after == before, GetParam().KeepsBody);
    EXPECT_NEAR(HeightOf(scene, crate), height + speed * Scene::kDt, 0.01f);
    EXPECT_NEAR(scene.Simulation().GetLinearVelocity(after).Y, speed, 0.2f);
    EXPECT_EQ(scene.Simulation().BodyCount(), 1u);

    const std::uint64_t made = scene.Step.GetRigidBodies().BodySetVersion();
    scene.Tick(10);
    EXPECT_EQ(scene.Step.GetRigidBodies().BodySetVersion(), made) << "made again with nothing written";
}

INSTANTIATE_TEST_SUITE_P(Colliders, LiveBodyEdit, ::testing::ValuesIn(kEdits),
                         [](const auto& edit) { return edit.param.Name; });

TEST(LiveCollider, SettingsReachTheBody)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 50.0f, 0.0f));
    std::string refusal;
    ASSERT_TRUE(scene.Entities().AddResource<CollisionProfiles>().AddProfile(
        "Clip", std::vector<std::string>{ "World" }, std::vector<std::string>{ "Character" }, refusal));
    scene.Tick();
    Collider& collider = *scene.Entities().TryGet<Collider>(crate);
    collider.Friction = 0.9f;
    collider.Restitution = 0.5f;
    collider.Profile = CollisionProfilesOf(scene.Reader()).Find("Clip");
    scene.Entities().TryGet<RigidBody>(crate)->MotionQuality = BodyMotionQuality::Discrete;
    scene.Tick();
    const PhysicsBodyId body = scene.BodyOf(crate);
    EXPECT_FLOAT_EQ(scene.Simulation().GetFriction(body), 0.9f);
    EXPECT_FLOAT_EQ(scene.Simulation().GetRestitution(body), 0.5f);
    EXPECT_EQ(scene.Simulation().GetMotionQuality(body), BodyMotionQuality::Discrete);
    EXPECT_EQ(scene.Simulation().GetCollisionFilter(body),
              (CollisionFilter{ .Is = CollisionChannels::World, .Meets = CollisionChannels::Character }));
}

TEST(LiveCollider, ASettledCrateFollowsAFloorThatShrinksAndGrows)
{
    Scene scene;
    const EntityId floor = scene.Solid(Scene::At(Vec3d::Zero()), kSlab, std::nullopt);
    const EntityId crate = scene.Crate(Vec3d(0.0f, 1.0f, 0.0f));
    scene.Tick(120);
    ASSERT_FALSE(scene.Simulation().IsBodyActive(scene.BodyOf(crate)));

    scene.Entities().TryGet<Collider>(floor)->Shape = CollisionShape::MakeBox(Vec3d(5.0f, 0.25f, 5.0f));
    scene.Tick(120);
    EXPECT_NEAR(HeightOf(scene, crate), 0.75f, 0.03f);

    ASSERT_FALSE(scene.Simulation().IsBodyActive(scene.BodyOf(crate)));
    scene.Entities().TryGet<LocalTransform>(floor)->Value.Scale = Vec3d(1.0f, 1.2f, 1.0f);
    scene.Tick(120);
    EXPECT_NEAR(HeightOf(scene, crate), 0.8f, 0.03f) << "the entity's scale";
}

TEST(LiveCollider, AMovingBodyTakesItsEntitysNewScale)
{
    Scene scene;
    (void)scene.Solid(Scene::At(Vec3d::Zero()), kSlab, std::nullopt);
    const EntityId crate = scene.Crate(Vec3d(0.0f, 1.0f, 0.0f));
    scene.Tick(5);
    scene.Entities().TryGet<LocalTransform>(crate)->Value.Scale = Vec3d(2.0f, 2.0f, 2.0f);
    scene.Tick();
    EXPECT_NEAR(scene.Simulation().GetLocalBounds(scene.BodyOf(crate)).Max.Y, 1.0f, 0.01f);
}

TEST(LiveCollider, AFloorMadeASensorLetsWhatRestsOnItFallAndSensesIt)
{
    Scene scene;
    const EntityId floor = scene.Solid(Scene::At(Vec3d::Zero()), kSlab, std::nullopt);
    const EntityId crate = scene.Crate(Vec3d(0.0f, 1.0f, 0.0f));
    scene.Tick(120);
    scene.Entities().TryGet<Collider>(floor)->IsTrigger = true;
    scene.Tick(120);
    EXPECT_EQ(scene.Simulation().SensorCount(), 1u);
    EXPECT_LT(HeightOf(scene, crate), -5.0f);

    scene.Entities().TryGet<Collider>(floor)->IsTrigger = false;
    scene.Tick();
    EXPECT_EQ(scene.Simulation().SensorCount(), 0u);
}

TEST(LiveCollider, MotionFollowsTheRigidBodyThatComesChangesAndGoes)
{
    Scene scene;
    const EntityId block = scene.Solid(Scene::At(Vec3d(0.0f, 10.0f, 0.0f)), Vec3d(0.5f, 0.5f, 0.5f), std::nullopt);
    scene.Tick(10);
    EXPECT_FLOAT_EQ(HeightOf(scene, block), 10.0f);

    scene.Entities().AddComponent<RigidBody>(block, RigidBody{ .Motion = BodyMotion::Dynamic });
    scene.Tick(30);
    const float fallen = HeightOf(scene, block);
    EXPECT_LT(fallen, 9.0f);

    scene.Entities().TryGet<RigidBody>(block)->Motion = BodyMotion::Kinematic;
    scene.Tick(10);
    EXPECT_NEAR(HeightOf(scene, block), fallen, 1e-4f) << "it stops where it was";

    scene.Entities().RemoveComponent<RigidBody>(block);
    scene.Tick(10);
    EXPECT_NEAR(HeightOf(scene, block), fallen, 1e-4f);
    EXPECT_EQ(scene.Simulation().BodyCount(), 1u);
}

TEST(LiveCollider, AJointHoldsTheBodyMadeAgain)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 4.0f, 0.0f));
    const EntityId joint = scene.Join({ .Kind = JointKind::Ball, .B = scene.Ref(crate) },
                                      Scene::At(Vec3d(0.0f, 5.0f, 0.0f)));
    scene.Tick(10);
    ASSERT_TRUE(scene.IsMade(joint));
    scene.Entities().TryGet<Collider>(crate)->Shape = CollisionShape::MakeSphere(0.4f);
    scene.Tick(60);
    EXPECT_TRUE(scene.IsMade(joint));
    EXPECT_NEAR(HeightOf(scene, crate), 4.0f, 0.02f);
}

TEST(LiveCollider, AShapeTheBackendRefusesHasNoBodyUntilItIsMended)
{
    Scene scene;
    const EntityId crate = scene.Crate(Vec3d(0.0f, 50.0f, 0.0f));
    scene.Tick(5);
    const Vec3d place = scene.Reader().TryGet<LocalTransform>(crate)->Value.Position;
    scene.Entities().TryGet<Collider>(crate)->Shape = CollisionShape::MakeSphere(-1.0f);
    scene.Tick(5);
    EXPECT_FALSE(scene.BodyOf(crate).IsValid());
    EXPECT_EQ(scene.Step.GetRigidBodies().BodyCount(), 0u);
    EXPECT_EQ(scene.Reader().TryGet<LocalTransform>(crate)->Value.Position, place);

    scene.Entities().TryGet<Collider>(crate)->Shape = CollisionShape::MakeSphere(0.5f);
    scene.Tick();
    EXPECT_TRUE(scene.BodyOf(crate).IsValid());
}

TEST(LiveCollider, AWriteWhileItsZoneSleepsIsThereWhenItWakes)
{
    Scene scene;
    const EntityId floor = scene.Solid(Scene::At(Vec3d::Zero()), kSlab, std::nullopt);
    scene.Tick();
    scene.Sleep(Scene::kHere);
    scene.Entities().TryGet<Collider>(floor)->Shape = CollisionShape::MakeBox(Vec3d(1.0f, 2.0f, 1.0f));
    scene.Tick(3);
    scene.Wake(Scene::kHere);
    scene.Tick();
    EXPECT_NEAR(scene.Simulation().GetLocalBounds(scene.BodyOf(floor)).Max.Y, 2.0f, 1e-4f);
}

// Between ticks, as where a snapshot is applied: nothing has propagated or stepped yet.
TEST(LiveCollider, BodiesCanBeBroughtUpToDateBetweenTicks)
{
    Scene scene;
    const EntityId parent = scene.Place(Scene::At(Vec3d(20.0f, 0.0f, 0.0f)));
    const EntityId floor = scene.Solid(Scene::At(Vec3d::Zero()), kSlab, std::nullopt);
    scene.Tick(3);
    scene.Entities().TryGet<Collider>(floor)->Shape = CollisionShape::MakeBox(Vec3d(5.0f, 1.5f, 5.0f));
    const EntityId arrived = scene.Solid(Scene::At(Vec3d::Zero()), kSlab, std::nullopt);
    scene.Entities().AddComponent<Parent>(arrived, { parent });

    scene.Step.SyncBodiesBetweenTicks(scene.Entities());

    const auto topAt = [&](float x) {
        return PhysicsQueries(scene.Simulation())
            .Raycast(Vec3d(x, 10.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 20.0f, PhysicsQueryFilter{})
            .Point.Y;
    };
    EXPECT_NEAR(topAt(0.0f), 1.5f, 1e-3f);
    EXPECT_NEAR(topAt(20.0f), 0.5f, 1e-3f) << "one that has just arrived, where its parent puts it";
}

TEST(LiveCollider, ACharactersProfileIsFollowed)
{
    Scene scene;
    std::string refusal;
    ASSERT_TRUE(scene.Entities().AddResource<CollisionProfiles>().AddProfile(
        "Unseen", std::vector<std::string>{ "Character" }, std::vector<std::string>{ "World" }, refusal));
    const EntityId character = scene.Place(Scene::At(Vec3d::Zero()));
    scene.Entities().AddComponent<CharacterController>(character, CharacterController{});
    scene.Entities().AdvanceFrame();
    CharacterMoverPool pool(scene.Simulation());
    pool.Reconcile(scene.Entities(), scene.Active);
    const PhysicsBodyId body = pool.BodyOf(scene.Reader(), character);
    EXPECT_EQ(scene.Simulation().GetCollisionFilter(body), kCharacterCollision);

    scene.Entities().AdvanceFrame();
    scene.Entities().TryGet<CharacterController>(character)->Profile =
        CollisionProfilesOf(scene.Reader()).Find("Unseen");
    pool.Reconcile(scene.Entities(), scene.Active);
    EXPECT_EQ(pool.BodyOf(scene.Reader(), character), body);
    EXPECT_EQ(scene.Simulation().GetCollisionFilter(body),
              (CollisionFilter{ .Is = CollisionChannels::Character, .Meets = CollisionChannels::World }));
}
