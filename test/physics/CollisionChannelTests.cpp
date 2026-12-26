// What meets what is data: a body, a character, a query and a sensor each meet what is on
// a channel they respond to and responds to theirs.

#include "ContactScene.h"

#include <ecs/World.h>
#include <physics/CharacterMover.h>
#include <physics/CharacterMoverPool.h>
#include <physics/CollisionProfiles.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/SensorOverlaps.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

using namespace ContactScene;

namespace
{
constexpr EntityId kOther{ 3, 1 };
constexpr std::uint32_t kGlass = 1u << kFirstGameCollisionChannel;
constexpr std::uint32_t kSmoke = kGlass << 1;

BodyDesc With(BodyDesc desc, CollisionFilter collision)
{
    desc.Collision = collision;
    return desc;
}

// Two metres thick along x, its near face at x = `face`.
BodyDesc Wall(float face, EntityId entity)
{
    return Solid(entity, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(1.0f, 4.0f, 4.0f)),
                 Vec3d(face + 1.0f, 0.0f, 0.0f));
}

RaycastHit RayAlongX(const PhysicsWorld& world, CollisionFilter collision)
{
    return PhysicsQueries(world).Raycast(Vec3d(0.0f, 1.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f), 50.0f,
                                         PhysicsQueryFilter{ .Collision = collision });
}

// How far along x a character walks in two seconds at 3 m/s, over a floor.
float WalkedAlongX(PhysicsWorld& world, CollisionFilter collision)
{
    CharacterMoverConfig config;
    config.Collision = collision;
    CharacterMover mover(world, config, Vec3d(0.0f, 0.95f, 0.0f));
    CharacterMoveRequest request(Vec3d(0.0f, -9.81f, 0.0f), Vec3d::Up());
    request.Velocity = Vec3d(3.0f, -1.0f, 0.0f);
    request.DeltaSeconds = kDt;
    for (int tick = 0; tick < 120; ++tick)
        (void)mover.Move(request);
    return static_cast<float>(mover.GetPosition().X);
}
} // namespace

TEST(CollisionChannels, ACustomChannelBlocksOnlyWhatItSays)
{
    PhysicsWorld world;
    // A shelf at y = 2 that props alone rest on, over the ground.
    const CollisionFilter shelf{ .Is = kGlass, .Meets = CollisionChannels::Prop };
    (void)world.AddBody(Ground());
    BodyDesc slab = Ground(kOther);
    slab.Position.Y += 2.0f;
    (void)world.AddBody(With(slab, shelf));

    const PhysicsBodyId prop = world.AddBody(Crate(Vec3d(0.0f, 4.0f, 0.0f)));
    const PhysicsBodyId smoke = world.AddBody(
        With(Crate(Vec3d(5.0f, 4.0f, 0.0f)), { .Is = kSmoke, .Meets = CollisionChannels::World | kGlass }));
    StepTimes(world, 180);

    EXPECT_NEAR(Height(world, prop), 2.5f, 0.05f);
    EXPECT_NEAR(Height(world, smoke), 0.5f, 0.05f) << "the shelf does not meet it, though it meets the shelf";
}

TEST(CollisionChannels, AProfileHoldsForARayACharacterAndAProp)
{
    // What a clip for characters is: in the world, met by them alone.
    const CollisionFilter clip{ .Is = CollisionChannels::World, .Meets = CollisionChannels::Character };
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    (void)world.AddBody(With(Wall(2.0f, kOther), clip));

    EXPECT_FALSE(RayAlongX(world, kShotQuery).Hit);
    EXPECT_LT(WalkedAlongX(world, kCharacterCollision), 2.0f);
    BodyDesc thrown = Crate(Vec3d(0.0f, 2.0f, 0.0f));
    thrown.GravityScale = 0.0f;
    const PhysicsBodyId crate = world.AddBody(thrown);
    world.SetLinearVelocity(crate, Vec3d(5.0f, 0.0f, 0.0f));
    StepTimes(world, 120);
    EXPECT_GT(world.GetBodyTransform(crate).Position.X, 8.0f);
}

TEST(CollisionChannels, ARayOnShotPassesABodyThatDoesNotMeetShot)
{
    PhysicsWorld world;
    const CollisionFilter curtain{ .Is = CollisionChannels::World,
                                   .Meets = kWorldCollision.Meets & ~CollisionChannels::Shot };
    (void)world.AddBody(With(Wall(2.0f, kOther), curtain));
    (void)world.AddBody(Wall(10.0f, kGround));

    EXPECT_EQ(RayAlongX(world, kShotQuery).Entity, kGround);
    EXPECT_EQ(RayAlongX(world, kSightQuery).Entity, kOther);
    EXPECT_EQ(RayAlongX(world, kAnyQuery).Entity, kOther);
}

TEST(CollisionChannels, ACharacterWalksThroughWhatItsProfileDoesNotMeet)
{
    const CollisionFilter ghost{ .Is = CollisionChannels::Character, .Meets = CollisionChannels::World };
    PhysicsWorld world;
    (void)world.AddBody(Ground());
    BodyDesc block = Wall(2.0f, kOther);
    block.Motion = BodyMotion::Kinematic;
    block.Layer = CollisionLayer::Moving;
    const PhysicsBodyId prop = world.AddBody(With(block, kPropCollision));

    EXPECT_LT(WalkedAlongX(world, kCharacterCollision), 2.0f);
    EXPECT_GT(WalkedAlongX(world, ghost), 5.0f) << "a prop it does not meet held it";

    world.RemoveBody(prop);
    (void)world.AddBody(block);
    EXPECT_LT(WalkedAlongX(world, ghost), 2.0f) << "a platform is of the level as well";
}

TEST(CollisionChannels, AShotPassesACharacterThatDoesNotMeetShot)
{
    PhysicsWorld world;
    CharacterMoverConfig config;
    config.Owner = kMover;
    const CharacterMover met(world, config, Vec3d(5.0f, 1.0f, 0.0f));
    EXPECT_EQ(RayAlongX(world, kShotQuery).Entity, kMover);

    PhysicsWorld other;
    config.Collision.Meets &= ~CollisionChannels::Shot;
    const CharacterMover passed(other, config, Vec3d(5.0f, 1.0f, 0.0f));
    EXPECT_FALSE(RayAlongX(other, kShotQuery).Hit);
    EXPECT_EQ(RayAlongX(other, kSightQuery).Entity, kMover);
}

TEST(CollisionChannels, ASensorSensesOnlyWhatItMeets)
{
    const auto senses = [](CollisionFilter collision) {
        PhysicsWorld world;
        BodyDesc sensor = Solid(kGround, BodyMotion::Static, CollisionShape::MakeBox(Vec3d(2.0f, 2.0f, 2.0f)),
                                Vec3d::Zero());
        sensor.IsTrigger = true;
        sensor.Layer = CollisionLayer::Trigger;
        (void)world.AddBody(With(sensor, collision));
        (void)world.AddBody(Crate(Vec3d::Zero()));
        CharacterMover mover(world, {}, Vec3d::Zero());
        SensorOverlaps overlaps;
        overlaps.Begin();
        world.ObserveSensors(overlaps);
        mover.ObserveSensors(kOther, overlaps);
        EXPECT_TRUE(overlaps.Commit(1));
        std::vector<EntityId> entered;
        for (const SensorOccurrence& occurrence : overlaps.Occurrences())
            entered.push_back(occurrence.Pair.Activator);
        return entered;
    };
    EXPECT_EQ(senses(kWorldCollision), (std::vector<EntityId>{ kMover, kOther }));
    EXPECT_EQ(senses({ .Is = CollisionChannels::World, .Meets = CollisionChannels::Character }),
              (std::vector<EntityId>{ kOther }));
    EXPECT_EQ(senses({ .Is = CollisionChannels::World, .Meets = CollisionChannels::Prop }),
              (std::vector<EntityId>{ kMover }));
}

// The exclusion gives both a pair filter, and including them takes it away again.
TEST(CollisionChannels, ABodyKeepsItsChannelsAsItsOtherRulesComeAndGo)
{
    PhysicsWorld world;
    const PhysicsBodyId ground = world.AddBody(Ground());
    const PhysicsBodyId ghost = world.AddBody(
        With(Crate(Vec3d(0.0f, 1.0f, 0.0f)), { .Is = CollisionChannels::Prop, .Meets = CollisionChannels::Prop }));
    const PhysicsBodyId plain = world.AddBody(Crate(Vec3d(5.0f, 1.0f, 0.0f), kOther));
    world.ExcludePair(ghost, ground);
    world.IncludePair(ghost, ground);
    world.ExcludePair(plain, ghost);
    StepTimes(world, 60);
    EXPECT_LT(Height(world, ghost), -1.0f);
    EXPECT_NEAR(Height(world, plain), 0.5f, 0.05f) << "a filter for another pair changed what it meets";
}

// The rows of kLayerDefaults (PhysicsLayers.h), as bodies are really made.
TEST(CollisionChannels, ABodyMadeWithoutAFilterHasItsKindsDefault)
{
    PhysicsWorld world;
    const auto made = [&world](BodyMotion motion, CollisionLayer layer) {
        BodyDesc desc = Crate(Vec3d::Zero());
        desc.Motion = motion;
        desc.Layer = layer;
        desc.IsTrigger = layer == CollisionLayer::Trigger;
        return world.AddBody(desc);
    };
    const auto filterOf = [&](BodyMotion motion, CollisionLayer layer) {
        return world.GetCollisionFilter(made(motion, layer));
    };
    EXPECT_EQ(filterOf(BodyMotion::Static, CollisionLayer::Static), kWorldCollision);
    EXPECT_EQ(filterOf(BodyMotion::Dynamic, CollisionLayer::Moving), kPropCollision);
    EXPECT_EQ(filterOf(BodyMotion::Kinematic, CollisionLayer::Moving), kPlatformCollision);
    EXPECT_EQ(filterOf(BodyMotion::Static, CollisionLayer::Trigger), IgnoringDebris(kWorldCollision));
    EXPECT_EQ(filterOf(BodyMotion::Kinematic, CollisionLayer::Trigger), IgnoringDebris(kPlatformCollision));

    const PhysicsBodyId set = made(BodyMotion::Static, CollisionLayer::LocalCollision);
    EXPECT_EQ(world.GetCollisionFilter(set), kWorldCollision);
    const PhysicsBodyId atSet = made(BodyMotion::Dynamic, CollisionLayer::Moving);
    world.SetBodyStaticCollision(atSet, { .UsesLocalSet = true, .LocalSet = set });
    EXPECT_EQ(world.GetCollisionFilter(atSet), kPropCollision);
    EXPECT_EQ(CharacterMoverConfig{}.Collision, kCharacterCollision);
    EXPECT_EQ(world.GetCollisionFilter(PhysicsBodyId{}), CollisionFilter{});
}
