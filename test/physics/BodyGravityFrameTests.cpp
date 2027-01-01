// A rigid body falls by its entity's GravityFrame (docs/physics/rigid-bodies.md, "A body's own gravity").

#include "../support/TurnedUps.h"
#include "AuthoredJointScene.h"
#include "BodyTrace.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace
{
// Its up is -X, so a wall whose face is at x = 10 is its floor.
const Quatf kOntoTheWall = TurnedByDegrees(0.0f, 0.0f, 90.0f);
const Vec3d kOffTheWall(-1.0f, 0.0f, 0.0f);
constexpr float kFace = 10.0f;
constexpr float kHalf = 0.5f;
// The backend lets what rests sink in by up to 2 cm.
constexpr float kNear = 0.025f;
constexpr int kTicksToRest = 300;

class FramedCrates : public AuthoredJointScene
{
public:
    FramedCrates()
    {
        (void)Solid(At(Vec3d(0.0f, -0.5f, 0.0f)), Vec3d(30.0f, 0.5f, 30.0f), std::nullopt);
        (void)Solid(At(Vec3d(kFace + 0.5f, 10.0f, 0.0f)), Vec3d(0.5f, 10.0f, 30.0f), std::nullopt);
    }

    EntityId CrateThatFalls(const Quatf& turn, const Vec3d& position, StoragePartitionId partition = kHere)
    {
        const EntityId crate = Crate(position, partition);
        Entities().AddComponent<GravityFrame>(crate, GravityFrameTurnedBy(turn));
        return crate;
    }
    bool TurnTo(EntityId entity, const Quatf& turn) { return SetGravityFrame(Entities(), entity, turn, { "test" }); }

    bool Awake(EntityId entity) { return Simulation().IsBodyActive(BodyOf(entity)); }
    Vec3d Place(EntityId entity) { return PoseOf(entity).Position; }
    using AuthoredJointScene::Place;
    void ExpectOnTheWall(EntityId crate)
    {
        EXPECT_NEAR(Place(crate).X, kFace - kHalf, kNear);
        EXPECT_FALSE(Awake(crate));
        EXPECT_TRUE(Reader().TryGet<RigidBody>(crate)->Asleep);
    }
};
} // namespace

TEST(BodyGravityFrame, ACrateFallsToTheWallItsFrameSaysAndSleepsOnIt)
{
    FramedCrates scene;
    const EntityId crate = scene.CrateThatFalls(kOntoTheWall, Vec3d(7.0f, 5.0f, 0.0f));
    scene.Tick(kTicksToRest);
    scene.ExpectOnTheWall(crate);
    EXPECT_NEAR(scene.Place(crate).Y, 5.0f, kNear) << "and not down it";
}

TEST(BodyGravityFrame, ATurnWakesItAndWhatLeavesItsUpAloneDoesNot)
{
    FramedCrates scene;
    const EntityId crate = scene.CrateThatFalls(Quatf::Identity(), Vec3d(7.0f, kHalf, 0.0f));
    scene.Tick(kTicksToRest);
    ASSERT_FALSE(scene.Awake(crate));
    ASSERT_TRUE(scene.TurnTo(crate, TurnedByDegrees(0.0f, 90.0f, 0.0f)));
    scene.Tick(3);
    EXPECT_FALSE(scene.Awake(crate)) << "a turn about up is no other way to fall";

    ASSERT_TRUE(scene.TurnTo(crate, kOntoTheWall));
    scene.Tick();
    EXPECT_TRUE(scene.Awake(crate));
    scene.Tick(kTicksToRest);
    scene.ExpectOnTheWall(crate);
    for (int tick = 0; tick < 3; ++tick)
    {
        ASSERT_TRUE(scene.TurnTo(crate, kOntoTheWall));
        scene.Tick();
        EXPECT_FALSE(scene.Awake(crate)) << "it was told the same again";
    }
}

// A stack that settles, with whatever frame each of its crates has.
TEST(BodyGravityFrame, OneThatKeepsTheWorldsUpChangesNoBit)
{
    const auto trace = [](std::optional<Quatf> turn) {
        FramedCrates scene;
        std::vector<EntityId> crates;
        for (int level = 0; level < 4; ++level)
        {
            const Vec3d at(0.1f * static_cast<float>(level), 0.6f + 1.1f * static_cast<float>(level), 0.05f);
            crates.push_back(turn ? scene.CrateThatFalls(*turn, at) : scene.Crate(at));
        }
        std::uint64_t hash = kFnv1aOffsetBasis;
        for (int tick = 0; tick < kTicksToRest; ++tick)
        {
            scene.Tick();
            std::vector<PhysicsBodyId> bodies;
            for (const EntityId crate : crates)
                bodies.push_back(scene.BodyOf(crate));
            HashBodies(hash, scene.Simulation(), bodies);
            EXPECT_EQ(scene.Simulation().OwnUpCount(), 0u);
        }
        return hash;
    };
    const std::uint64_t without = trace(std::nullopt);
    EXPECT_EQ(trace(Quatf::Identity()), without);
    EXPECT_EQ(trace(TurnedByDegrees(0.0f, 37.0f, 0.0f)), without) << "turned about its up alone";
}

// Only a root carries a frame.
TEST(BodyGravityFrame, ABodyOnAChildFallsAsItsRootDoes)
{
    FramedCrates scene;
    const EntityId root = scene.Place(FramedCrates::At(Vec3d::Zero()));
    scene.Entities().AddComponent<GravityFrame>(root, GravityFrameTurnedBy(kOntoTheWall));
    const EntityId crate = scene.Crate(Vec3d(7.0f, 5.0f, 0.0f));
    scene.Entities().AddComponent<Parent>(crate, Parent{ root });
    scene.Tick(kTicksToRest);
    scene.ExpectOnTheWall(crate);

    ASSERT_TRUE(scene.TurnTo(root, Quatf::Identity()));
    scene.Tick(kTicksToRest);
    EXPECT_NEAR(scene.Place(crate).Y, kHalf, kNear) << "to the floor when its root is turned back";
}

TEST(BodyGravityFrame, ABodyMadeAgainGoesOnFallingItsWay)
{
    FramedCrates scene;
    const EntityId recut = scene.CrateThatFalls(kOntoTheWall, Vec3d(5.0f, 5.0f, 0.0f));
    const EntityId away = scene.CrateThatFalls(kOntoTheWall, Vec3d(5.0f, 5.0f, 4.0f), FramedCrates::kNextRoom);
    scene.Tick(5);
    const PhysicsBodyId before = scene.BodyOf(recut);
    scene.Entities().TryGet<Collider>(recut)->Shape = CollisionShape::MakeBox(Vec3d(kHalf, kHalf, 0.4f));
    scene.Sleep(FramedCrates::kNextRoom);
    EXPECT_EQ(scene.Simulation().OwnUpCount(), 1u) << "a zone that is out leaves nothing behind";
    scene.Tick(5);
    EXPECT_NE(scene.BodyOf(recut), before);
    scene.Wake(FramedCrates::kNextRoom);
    scene.Tick(kTicksToRest);
    for (const EntityId crate : { recut, away })
    {
        scene.ExpectOnTheWall(crate);
        EXPECT_NEAR(scene.Place(crate).Y, 5.0f, kNear);
    }
}

TEST(BodyGravityFrame, ASaveInMidFallFallsOnItsOwnWay)
{
    FramedCrates scene;
    const EntityId crate = scene.CrateThatFalls(kOntoTheWall, Vec3d(5.0f, 5.0f, 0.0f));
    const PersistentEntityId id = scene.Named(crate).Target;
    scene.Tick(10);
    const std::vector<JsonValue> saved = scene.Save(FramedCrates::kHere);
    AuthoredJointScene loaded;
    loaded.Load(saved, FramedCrates::kHere);
    scene.Tick(20);
    loaded.Tick(20);
    const Vec3d fallen = loaded.PoseOf(loaded.Find(id)).Position;
    EXPECT_GT(fallen.X, 5.5f);
    EXPECT_LT((fallen - scene.Place(crate)).Magnitude(), 1.0e-4f);
}

TEST(BodyGravityFrame, ItsScaleIsOfItsOwnWay)
{
    FramedCrates scene;
    const EntityId crate = scene.CrateThatFalls(kOntoTheWall, Vec3d(0.0f, 5.0f, 0.0f));
    scene.Entities().TryGet<RigidBody>(crate)->GravityScale = 0.0f;
    scene.Tick(30);
    EXPECT_EQ(scene.Place(crate), Vec3d(0.0f, 5.0f, 0.0f));
    scene.Entities().TryGet<RigidBody>(crate)->GravityScale = 2.0f;
    scene.Tick(30);
    EXPECT_LT((scene.Simulation().GetLinearVelocity(scene.BodyOf(crate)) + kOffTheWall * (9.81f * 2.0f * 0.5f)).Magnitude(),
              0.02f);
}
