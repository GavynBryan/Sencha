// Each thing a level builds from joints, stopped half way through moving and brought back: by a save and
// a load, and by its zone leaving and returning.

#include "AuthoredJointScene.h"
#include "BodyTrace.h"

#include <core/hash/Fnv1a.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

namespace
{
using Scene = AuthoredJointScene;
constexpr StoragePartitionId kRoom = Scene::kNextRoom;

// What it is made of, by the name a save keeps.
struct Built
{
    std::vector<PersistentEntityId> Moving;
    std::vector<PersistentEntityId> Joints;
};

struct Device
{
    const char* Name;
    Built (*Build)(Scene&);
    float Within = 0.02f; // metres off its course after coming back
};

EntityId Part(Scene& scene, const Vec3d& at, const Vec3d& halfExtents, float mass, const Vec3d& velocity = Vec3d::Zero(),
              const Vec3d& spin = Vec3d::Zero())
{
    const EntityId part = scene.Solid(Scene::At(at), halfExtents, BodyMotion::Dynamic, kRoom);
    RigidBody& body = *scene.Entities().TryGet<RigidBody>(part);
    body.Mass = mass;
    body.LinearVelocity = velocity;
    body.AngularVelocity = spin;
    return part;
}

PersistentEntityId Join(Scene& scene, const PhysicsJoint& joint, const Transform3f& pose)
{
    return scene.Ref(scene.Join(joint, pose, kRoom)).Target;
}

Built Door(Scene& scene)
{
    const HungDoor door(scene, { .MinAngle = -2.0f, .MaxAngle = 2.0f }, kRoom, kRoom);
    RigidBody& leaf = *scene.Entities().TryGet<RigidBody>(door.Door);
    leaf.AngularVelocity = Vec3d(0.0f, 1.0f, 0.0f);
    leaf.LinearVelocity = Vec3d(0.0f, 0.0f, -0.5f);
    return { { scene.Ref(door.Door).Target }, { scene.Ref(door.Joint).Target } };
}

// Stood on its pivot and falling over.
Built Lever(Scene& scene)
{
    const Quatf alongX = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), -std::numbers::pi_v<float> * 0.5f);
    const EntityId lever = Part(scene, Vec3d(0.0f, 1.6f, 0.0f), Vec3d(0.05f, 0.6f, 0.05f), 4.0f, Vec3d(0.0f, 0.0f, 0.3f),
                                Vec3d(0.5f, 0.0f, 0.0f));
    return { { scene.Ref(lever).Target },
             { Join(scene, { .Kind = JointKind::Hinge, .B = scene.Named(lever), .MinAngle = -0.9f, .MaxAngle = 0.9f },
                    Scene::At(Vec3d(0.0f, 1.0f, 0.0f), alongX)) } };
}

Built Pendulum(Scene& scene)
{
    const EntityId ball = Part(scene, Vec3d(3.0f, 5.0f, 0.0f), Vec3d(0.4f, 0.4f, 0.4f), 200.0f);
    return { { scene.Ref(ball).Target },
             { Join(scene, { .Kind = JointKind::Ball, .B = scene.Named(ball) }, Scene::At(Vec3d(0.0f, 5.0f, 0.0f))) } };
}

Built Pulley(Scene& scene)
{
    const EntityId light = Part(scene, Vec3d(0.0f, 2.0f, 0.0f), Vec3d(0.3f, 0.3f, 0.3f), 10.0f);
    const EntityId heavy = Part(scene, Vec3d(2.0f, 4.0f, 0.0f), Vec3d(0.3f, 0.3f, 0.3f), 12.0f);
    return { { scene.Ref(light).Target, scene.Ref(heavy).Target },
             { Join(scene, { .Kind = JointKind::Pulley, .A = scene.Named(light), .B = scene.Named(heavy),
                             .SecondWheel = Vec3d(2.0f, 0.0f, 0.0f) },
                    Scene::At(Vec3d(0.0f, 6.0f, 0.0f))) } };
}

// Placed level from its hook, so it swings down; tied to its weight as the Chain tool ties one.
Built Chain(Scene& scene)
{
    constexpr int kLinks = 8;
    constexpr float kSpacing = 0.25f;
    const Vec3d hook(0.0f, 6.0f, 0.0f);
    Built built;
    PersistableRef above{};
    for (int link = 0; link <= kLinks; ++link)
    {
        const float start = kSpacing * static_cast<float>(link);
        const bool isWeight = link == kLinks;
        const float half = isWeight ? 0.25f : kSpacing * 0.5f;
        const EntityId part = Part(scene, hook + Vec3d(start + half, 0.0f, 0.0f),
                                   isWeight ? Vec3d(half, half, half) : Vec3d(half, 0.04f, 0.04f), isWeight ? 40.0f : 1.0f);
        built.Moving.push_back(scene.Ref(part).Target);
        built.Joints.push_back(Join(scene, { .Kind = JointKind::Ball, .A = above, .B = scene.Named(part) },
                                    Scene::At(hook + Vec3d(start, 0.0f, 0.0f))));
        above = scene.Named(part);
    }
    built.Joints.push_back(Join(scene, { .Kind = JointKind::Distance, .B = above, .OffsetB = Vec3d(-0.25f, 0.0f, 0.0f) },
                                Scene::At(hook)));
    return built;
}

// What the solver has learnt of the pull along a chain is not saved, so its light links settle into it again.
constexpr std::array kDevices{ Device{ "Door", Door }, Device{ "Lever", Lever }, Device{ "Pendulum", Pendulum },
                               Device{ "Pulley", Pulley }, Device{ "Chain", Chain, 0.05f } };

class JointedDevice : public testing::TestWithParam<Device>
{
protected:
    static constexpr int kHalfWay = 25;

    static std::vector<Vec3d> Places(Scene& scene, const Built& built)
    {
        std::vector<Vec3d> places;
        for (const PersistentEntityId id : built.Moving)
            places.push_back(scene.PoseOf(scene.Find(id)).Position);
        return places;
    }

    static void ExpectAllMade(Scene& scene, const Built& built)
    {
        for (const PersistentEntityId id : built.Joints)
            EXPECT_TRUE(scene.IsMade(scene.Find(id)));
    }

    static void ExpectSamePlaces(const std::vector<Vec3d>& seen, const std::vector<Vec3d>& wanted)
    {
        ASSERT_EQ(seen.size(), wanted.size());
        for (std::size_t index = 0; index < seen.size(); ++index)
            EXPECT_LT((seen[index] - wanted[index]).Magnitude(), GetParam().Within) << "part " << index;
    }

    // Where it would have been with nothing in its way, half way and some time later.
    struct Course
    {
        std::vector<Vec3d> Start, HalfWay, Later;
    };
    static constexpr int kLater = 20;
    static Course Undisturbed()
    {
        Scene scene;
        const Built built = GetParam().Build(scene);
        Course course;
        scene.Tick();
        course.Start = Places(scene, built);
        scene.Tick(kHalfWay - 1);
        course.HalfWay = Places(scene, built);
        scene.Tick(kLater);
        course.Later = Places(scene, built);
        return course;
    }
};

INSTANTIATE_TEST_SUITE_P(Joints, JointedDevice, testing::ValuesIn(kDevices),
                         [](const testing::TestParamInfo<Device>& tested) { return std::string(tested.param.Name); });
} // namespace

TEST_P(JointedDevice, MovesOnFromASaveAsIfNothingHappened)
{
    const Course course = Undisturbed();
    ASSERT_GT((course.HalfWay.back() - course.Start.back()).Magnitude(), 0.05f) << "it is moving when it is saved";
    ASSERT_GT((course.Later.back() - course.HalfWay.back()).Magnitude(), 0.05f) << "and has further to go";
    Scene scene;
    const Built built = GetParam().Build(scene);
    scene.Tick(kHalfWay);
    const std::vector<JsonValue> saved = scene.Save(kRoom);

    Scene loaded;
    loaded.Load(saved, kRoom);
    loaded.Tick(kLater);
    ExpectAllMade(loaded, built);
    ExpectSamePlaces(Places(loaded, built), course.Later);
}

TEST_P(JointedDevice, MovesOnWhenItsZoneReturns)
{
    const Course course = Undisturbed();
    Scene scene;
    const Built built = GetParam().Build(scene);
    scene.Tick(kHalfWay);
    scene.Sleep(kRoom);
    scene.Tick(30);
    EXPECT_EQ(scene.Simulation().ConstraintCount(), 0u);
    scene.Wake(kRoom);
    scene.Tick(kLater);
    ExpectAllMade(scene, built);
    ExpectSamePlaces(Places(scene, built), course.Later);
}

TEST_P(JointedDevice, MovesTheSameTwice)
{
    const auto trace = [] {
        Scene scene;
        const Built built = GetParam().Build(scene);
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < 240; ++tick)
        {
            scene.Tick();
            std::vector<PhysicsBodyId> bodies;
            for (const PersistentEntityId id : built.Moving)
                bodies.push_back(scene.BodyOf(scene.Find(id)));
            HashBodies(hash, scene.Simulation(), bodies);
        }
        return hash;
    };
    EXPECT_EQ(trace(), trace());
}
