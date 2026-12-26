// Cosmetic particle collision against a physics world: swept paths, the three
// responses, rest, the per-frame ray budget and its fair shares, and contact
// effects through the spawn queue (docs/particles/runtime.md, "Collision").

#include "ParticleTestContent.h"
#include "../support/LooseContent.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <particles/ParticleSampling.h>
#include <physics/CharacterMoverPool.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <render/extract/ParticleExtraction.h>
#include <render/static_mesh/GpuStaticMesh.h>
#include <time/ActorTime.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <limits>
#include <fstream>
#include <string>
#include <vector>

namespace
{
struct Surfaces
{
    PhysicsWorld Physics{ PhysicsWorldConfig{ .MaxBodies = 64, .MaxBodyPairs = 64, .MaxContactConstraints = 64 } };
    PhysicsQueries Queries{ Physics };

    void Box(Vec3d centre, Vec3d half, bool trigger = false)
    {
        BodyDesc box;
        box.Shape = CollisionShape::MakeBox(half);
        box.Position = centre;
        box.Layer = trigger ? CollisionLayer::Trigger : CollisionLayer::Static;
        box.IsTrigger = trigger;
        (void)Physics.AddBody(box);
    }

    // Its top at y = 0.
    void Floor() { Box(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(50.0f, 0.5f, 50.0f)); }

    [[nodiscard]] ParticleEnvironment Around() const { return { .Collision = &Queries }; }
};

// Half the size an emitter gives its particles when it states none.
constexpr float kDefaultHalfSize = 0.05f;

// Particles leaving the emitter exactly along its normal at `speed`.
std::string Aimed(int count, float speed, std::string_view collision, std::string_view extra = {})
{
    return std::format(R"({{ "emitters": [ {{ "max_particles": 64, "bursts": [ {{ "count": {} }} ], "lifetime": [10, 10],
        "shape": "cone", "angle": 0, "speed": [{}, {}] {}{}{} }} ] }})",
                       count, speed, speed, collision.empty() ? "" : ", ", collision, extra);
}

struct Particle
{
    Vec3d Position;
    Vec3d Velocity;
    bool Resting = false;
};

std::vector<Particle> Particles(const ParticleTestContent& content)
{
    std::vector<Particle> out;
    const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
    content.ForEachParticle([&](const ParticleEmitterView&, std::size_t index) {
        out.push_back({ Vec3d(columns.PositionX[index], columns.PositionY[index], columns.PositionZ[index]),
                        Vec3d(columns.VelocityX[index], columns.VelocityY[index], columns.VelocityZ[index]),
                        columns.RestAge[index] != kParticleMoving });
    });
    return out;
}

ParticleEffectHandle Start(ParticleTestContent& content, DataAssetHandle effect, Vec3d at, Vec3d normal,
                           std::uint64_t seed = 1)
{
    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = effect, .Point = at, .Normal = normal, .Seed = seed }));
    content.Runtime.Update(content.Effects, 0.0);
    return content.Runtime.Started().empty() ? ParticleEffectHandle{} : content.Runtime.Started().back();
}

std::uint32_t CountOf(const ParticleTestContent& content, ParticleEffectHandle effect)
{
    const ParticleEffectInstance* instance = content.Runtime.Find(effect);
    return instance != nullptr ? instance->Emitters[0].Count : 0;
}
} // namespace

TEST(ParticleCollision, AFastParticleIsSweptSoItCannotTunnelThroughAThinWall)
{
    Surfaces world;
    world.Box(Vec3d(5.0f, 0.0f, 0.0f), Vec3d(0.025f, 5.0f, 5.0f));
    ParticleTestContent content;
    const DataAssetHandle stopping = content.Add("asset://stop.sdata", Aimed(1, 200.0f, R"("collides": true, "on_contact": "stop")"));
    const DataAssetHandle passing = content.Add("asset://pass.sdata", Aimed(1, 200.0f, ""));
    (void)Start(content, stopping, Vec3d::Zero(), Vec3d(1.0f, 0.0f, 0.0f));
    (void)Start(content, passing, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.1, world.Around());

    const std::vector<Particle> particles = Particles(content);
    ASSERT_EQ(particles.size(), 2u);
    EXPECT_NEAR(particles[0].Position.X, 4.975f - kParticleContactSeparation - kDefaultHalfSize, 1.0e-3f)
        << "20 m in one step, stopped with its surface at the wall's near face";
    EXPECT_TRUE(particles[0].Resting);
    EXPECT_NEAR(particles[1].Position.X, 20.0f, 1.0e-3f) << "an emitter that does not collide passes through";
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 1u);
    EXPECT_EQ(content.Runtime.LastUpdate().Collisions, 1u);
}

TEST(ParticleCollision, ABounceKeepsItsRestitutionAlongTheNormalAndLosesItsFrictionAlongTheSurface)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add(
        "asset://bounce.sdata",
        Aimed(1, 5.0f, R"("collides": true, "on_contact": "bounce", "restitution": 0.5, "friction": 0.2)"));
    (void)Start(content, effect, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.6f, -0.8f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5, world.Around());

    const std::vector<Particle> particles = Particles(content);
    ASSERT_EQ(particles.size(), 1u);
    // Moving (3, -4) m/s, its surface meets the floor with its centre at
    // (0.7125, 0.05), 0.2375 s in; the rest of the step is reflected.
    EXPECT_NEAR(particles[0].Velocity.X, 3.0f * 0.8f, 1.0e-4f);
    EXPECT_NEAR(particles[0].Velocity.Y, 4.0f * 0.5f, 1.0e-4f);
    EXPECT_NEAR(particles[0].Position.X, 0.7125f + 0.7875f * 0.8f, 1.0e-3f);
    EXPECT_NEAR(particles[0].Position.Y, kParticleContactSeparation + kDefaultHalfSize + 1.05f * 0.5f, 1.0e-3f);
    EXPECT_FALSE(particles[0].Resting);
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 2u) << "one ray to the floor, one for what follows the bounce";
}

TEST(ParticleCollision, AStoppedParticleStaysWhereItStruckAndCostsNoMoreRays)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    const DataAssetHandle effect =
        content.Add("asset://stop.sdata", Aimed(1, 5.0f, R"("collides": true, "on_contact": "stop")", R"(, "gravity": 1)"));
    (void)Start(content, effect, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.6f, -0.8f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5, world.Around());
    std::vector<Particle> particles = Particles(content);
    ASSERT_EQ(particles.size(), 1u);
    EXPECT_TRUE(particles[0].Resting);
    EXPECT_NEAR(particles[0].Position.Y, kParticleContactSeparation + kDefaultHalfSize, 1.0e-3f);
    EXPECT_EQ(particles[0].Velocity, Vec3d::Zero());
    const Vec3d struck = particles[0].Position;

    content.Runtime.Update(content.Effects, 0.5, world.Around());
    particles = Particles(content);
    ASSERT_EQ(particles.size(), 1u);
    EXPECT_EQ(particles[0].Position, struck) << "gravity does not pull a resting particle through the floor";
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 0u);
}

TEST(ParticleCollision, ADisappearingParticleGoesTheStepItStrikes)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://die.sdata", Aimed(3, 5.0f, R"("collides": true, "on_contact": "destroy")"));
    (void)Start(content, effect, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5, world.Around());
    EXPECT_EQ(content.Runtime.LiveParticles(), 0u);
    EXPECT_EQ(content.Runtime.LastUpdate().Collisions, 3u);
    EXPECT_EQ(content.Runtime.LastUpdate().Expired, 3u);
}

TEST(ParticleCollision, BouncesDieAwayIntoRestOnTheSurface)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add(
        "asset://debris.sdata", Aimed(1, 0.0f, R"("collides": true, "restitution": 0.4, "friction": 0.5)", R"(, "gravity": 1)"));
    (void)Start(content, effect, Vec3d(0.0f, 1.0f, 0.0f), Vec3d::Up());
    std::uint32_t contacts = 0;
    for (int frame = 0; frame < 180; ++frame)
    {
        content.Runtime.Update(content.Effects, 1.0 / 60.0, world.Around());
        contacts += content.Runtime.LastUpdate().Collisions;
    }
    const std::vector<Particle> particles = Particles(content);
    ASSERT_EQ(particles.size(), 1u);
    EXPECT_TRUE(particles[0].Resting);
    EXPECT_NEAR(particles[0].Position.Y, kParticleContactSeparation + kDefaultHalfSize, 1.0e-3f);
    EXPECT_GT(contacts, 1u) << "it bounced before it settled";
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 0u) << "settled debris costs no rays";
}

// A particle is as big as it is drawn: its surface, not its centre, meets a
// surface, so it rests on the floor by half its size rather than sinking into it.
TEST(ParticleCollision, ASizedParticleRestsOnASurfaceRatherThanSinkingIntoIt)
{
    Surfaces world;
    world.Floor();
    world.Box(Vec3d(5.0f, 2.0f, 0.0f), Vec3d(0.5f, 2.0f, 2.0f));
    ParticleTestContent content;
    const std::string stop = R"("collides": true, "on_contact": "stop")";
    // Each falls 0.97 m in its first step: its centre ends 3 cm over the floor,
    // within its half size, so only a ray reaching past its centre finds the floor.
    const std::string falls = R"(, "size": [0.2, 0.2])";
    (void)Start(content, content.Add("asset://rock.sdata", Aimed(1, 9.7f, stop, falls)), Vec3d(0.0f, 1.0f, 0.0f),
                Vec3d::Down());
    (void)Start(content,
                content.Add("asset://chunk.sdata", Aimed(1, 9.7f, stop, std::string(falls) + R"(, "render": "mesh",
                                  "mesh": "asset://meshes/dev/cube.smesh")")),
                Vec3d(1.0f, 1.0f, 0.0f), Vec3d::Down());
    (void)Start(content,
                content.Add("asset://ring.sdata", Aimed(1, 9.7f, stop, std::string(falls) + R"(, "facing": "flat")")),
                Vec3d(2.0f, 1.0f, 0.0f), Vec3d::Down());
    // Against the side of a box: the particle stops its half size short of it.
    (void)Start(content, content.Add("asset://thrown.sdata", Aimed(1, 50.0f, stop, falls)), Vec3d(0.0f, 2.0f, 0.0f),
                Vec3d(1.0f, 0.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.1, world.Around());

    const std::vector<Particle> particles = Particles(content);
    ASSERT_EQ(particles.size(), 4u);
    EXPECT_TRUE(particles[0].Resting && particles[1].Resting && particles[3].Resting);
    EXPECT_FALSE(particles[2].Resting);
    EXPECT_NEAR(particles[0].Position.Y, 0.1f + kParticleContactSeparation, 1.0e-4f) << "a quad rests on its half size";
    EXPECT_NEAR(particles[1].Position.Y, 0.1f + kParticleContactSeparation, 1.0e-4f)
        << "a mesh rests on the sphere it is scaled into";
    EXPECT_NEAR(particles[2].Position.Y, 0.03f, 1.0e-4f) << "a flat quad lies in the plane it would rest on";
    EXPECT_NEAR(particles[3].Position.X, 4.5f - 0.1f - kParticleContactSeparation, 1.0e-4f);
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 4u);
    EXPECT_EQ(content.Runtime.LastUpdate().Collisions, 3u) << "the flat quad's path ends short of the floor";
}

// A particle already nearer a surface than its half size when it moves toward
// it is put back out to its half size, not left inside.
TEST(ParticleCollision, ASizedParticleStartingWithinItsSizeOfASurfaceIsPutBackOut)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    (void)Start(content,
                content.Add("asset://low.sdata", Aimed(1, 1.0f, R"("collides": true, "on_contact": "stop")",
                                                       R"(, "size": [0.2, 0.2])")),
                Vec3d(0.0f, 0.04f, 0.0f), Vec3d(0.8f, -0.6f, 0.0f));
    content.Runtime.Update(content.Effects, 0.1, world.Around());
    const std::vector<Particle> particles = Particles(content);
    ASSERT_EQ(particles.size(), 1u);
    EXPECT_TRUE(particles[0].Resting);
    EXPECT_NEAR(particles[0].Position.X, 0.0f, 1.0e-4f) << "it struck where it started";
    EXPECT_NEAR(particles[0].Position.Y, 0.1f + kParticleContactSeparation, 1.0e-4f);
}

TEST(ParticleCollision, NothingCollidesWithoutPhysicsOrWhereTheEmitterDoesNotAskTo)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    const DataAssetHandle colliding = content.Add("asset://c.sdata", Aimed(1, 10.0f, R"("collides": true)"));
    const DataAssetHandle plain = content.Add("asset://p.sdata", Aimed(1, 10.0f, ""));
    (void)Start(content, colliding, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    (void)Start(content, plain, Vec3d(1.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5);
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 0u) << "no physics, no rays";
    for (const Particle& particle : Particles(content))
        EXPECT_LT(particle.Position.Y, 0.0f);
}

TEST(ParticleCollision, TriggersAreAlwaysPassedThrough)
{
    Surfaces world;
    world.Box(Vec3d(0.0f, -0.5f, 0.0f), Vec3d(5.0f, 0.5f, 5.0f), true);
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://c.sdata", Aimed(1, 10.0f, R"("collides": true, "hits_characters": true)"));
    (void)Start(content, effect, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5, world.Around());
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 1u);
    EXPECT_EQ(content.Runtime.LastUpdate().Collisions, 0u);
}

TEST(ParticleCollision, CharactersArePassedThroughUnlessTheEmitterAsksToHitThem)
{
    Surfaces world;
    World ecs;
    ecs.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(ecs);
    ecs.RegisterComponent<MotionRequest>();
    ecs.RegisterComponent<KinematicState>();
    ecs.RegisterComponent<SupportState>();
    ecs.RegisterComponent<ActorTimeDilated>();
    CharacterMoverPool movers(world.Physics);
    const EntityId character = ecs.CreateEntity(StoragePartitionId::Default());
    ecs.AddComponent<LocalTransform>(character,
                                     LocalTransform{ Transform3f(Vec3d(5.0f, 1.4f, 0.0f), Quatf::Identity(), Vec3d::One()) });
    ecs.AddComponent<CharacterController>(character, CharacterController{});
    ecs.AddComponent<MotionRequest>(character, MotionRequest{});
    ecs.AddComponent<KinematicState>(character, KinematicState{});
    ecs.AddComponent<SupportState>(character, SupportState{});
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    movers.Reconcile(ecs, partitions);

    ParticleTestContent content;
    const DataAssetHandle ignoring = content.Add("asset://i.sdata", Aimed(1, 20.0f, R"("collides": true, "on_contact": "stop")"));
    const DataAssetHandle hitting =
        content.Add("asset://h.sdata", Aimed(1, 20.0f, R"("collides": true, "on_contact": "stop", "hits_characters": true)"));
    (void)Start(content, ignoring, Vec3d(0.0f, 1.4f, 0.0f), Vec3d(1.0f, 0.0f, 0.0f));
    (void)Start(content, hitting, Vec3d(0.0f, 1.4f, 0.1f), Vec3d(1.0f, 0.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5, world.Around());
    const std::vector<Particle> particles = Particles(content);
    ASSERT_EQ(particles.size(), 2u);
    EXPECT_NEAR(particles[0].Position.X, 10.0f, 1.0e-3f) << "characters are passed through by default";
    EXPECT_LT(particles[1].Position.X, 5.0f) << "stopped at the character's body";
    EXPECT_TRUE(particles[1].Resting);
}

TEST(ParticleCollision, TheRayBudgetIsExactAtItsLimitAndPastItEachChoiceDoesWhatItSays)
{
    for (const bool destroy : { false, true })
    {
        Surfaces world;
        world.Floor();
        ParticleTestContent content;
        const DataAssetHandle effect =
            content.Add("asset://b.sdata", Aimed(8, 10.0f, std::format(R"("collides": true, "on_contact": "stop", "out_of_rays": "{}")",
                                                                       destroy ? "destroy" : "skip")));
        content.Runtime.Settings.MaxCollisionRays = 8;
        (void)Start(content, effect, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
        content.Runtime.Update(content.Effects, 0.05, world.Around());
        EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 8u) << "at the limit, every particle is swept";
        EXPECT_EQ(content.Runtime.LastUpdate().RaysRefused, 0u);

        content.Runtime.Settings.MaxCollisionRays = 7;
        content.Runtime.Update(content.Effects, 0.15, world.Around());
        const ParticleUpdateStats& past = content.Runtime.LastUpdate();
        EXPECT_EQ(past.RaysCast, 7u);
        EXPECT_EQ(past.RaysRefused, 1u) << "one past the limit, one particle goes without";
        const std::vector<Particle> particles = Particles(content);
        if (destroy)
        {
            EXPECT_EQ(past.DestroyedOutOfRays, 1u);
            EXPECT_EQ(particles.size(), 7u) << "destroy: it is gone rather than passing through";
            for (const Particle& particle : particles)
                EXPECT_GE(particle.Position.Y, 0.0f);
        }
        else
        {
            EXPECT_EQ(past.DestroyedOutOfRays, 0u);
            ASSERT_EQ(particles.size(), 8u);
            EXPECT_EQ(std::ranges::count_if(particles, [](const Particle& particle) { return particle.Position.Y < 0.0f; }), 1)
                << "skip: it moved without a ray, through the floor";
        }
    }
}

TEST(ParticleCollision, AnEmitterAheadInTheStepCannotTakeTheRaysPromisedToOnesBehindIt)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content({ .Particles = 4096, .BlockSize = 32, .Effects = 8, .SpawnRequests = 8 });
    const std::string collision = R"("collides": true, "on_contact": "stop", "out_of_rays": "destroy")";
    const DataAssetHandle heavy = content.Add("asset://heavy.sdata", Aimed(60, 10.0f, collision));
    const DataAssetHandle light = content.Add("asset://light.sdata", Aimed(10, 10.0f, collision));
    const ParticleEffectHandle first = Start(content, heavy, Vec3d(0.0f, 5.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    const ParticleEffectHandle second = Start(content, light, Vec3d(1.0f, 5.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    content.Runtime.Settings.MaxCollisionRays = 40;
    content.Runtime.Update(content.Effects, 0.05, world.Around());
    EXPECT_EQ(CountOf(content, second), 10u) << "the light emitter keeps what its share covers";
    EXPECT_EQ(CountOf(content, first), 30u) << "the heavy one takes the rest, not the light one's share";
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 40u);
}

TEST(ParticleCollision, APausedEmitterIsPromisedNoRays)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content({ .Particles = 4096, .BlockSize = 32, .Effects = 8, .SpawnRequests = 8 });
    const DataAssetHandle effect = content.Add(
        "asset://falling.sdata", Aimed(60, 10.0f, R"("collides": true, "on_contact": "stop", "out_of_rays": "destroy")"));
    // Ten-second lives at 10 m/s reach 100 m, so the one behind is farther than that.
    const Vec3d ahead(0.0f, 5.0f, -20.0f), behind(0.0f, 5.0f, 500.0f);
    const ParticleEffectHandle seen = content.Hold(effect, ahead, 1, ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    const ParticleEffectHandle unseen = content.Hold(effect, behind, 2, ParticleSimulationSpace::World, ParticleInstanceKind::Placed);
    content.Runtime.Settings.MaxCollisionRays = 40;
    const ParticleViewer viewer =
        ParticleTestContent::ViewerOf(ParticleTestContent::CameraLooking(Vec3d::Zero(), Vec3d(0.0f, 0.0f, -1.0f)));
    content.Runtime.Admit(content.Effects);
    content.Runtime.Place(seen, ParticleTestContent::FrameAt(ahead), 0);
    content.Runtime.Place(unseen, ParticleTestContent::FrameAt(behind), 0);
    content.Runtime.Advance(content.Effects, 0.05, { .Collision = &world.Queries, .Viewers = std::span<const ParticleViewer>(&viewer, 1) });
    ASSERT_EQ(content.Runtime.LastUpdate().EffectsPaused, 1u);
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 40u) << "the whole budget goes to the emitter that can be seen";
    EXPECT_EQ(CountOf(content, seen), 40u);
    EXPECT_EQ(CountOf(content, unseen), 60u) << "the paused one keeps its particles where they were";
}

TEST(ParticleCollision, AnEmittersOwnRayCapHoldsBelowItsShare)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    const DataAssetHandle effect =
        content.Add("asset://capped.sdata", Aimed(10, 10.0f, R"("collides": true, "max_rays": 3)"));
    (void)Start(content, effect, Vec3d(0.0f, 5.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.05, world.Around());
    EXPECT_EQ(content.Runtime.LastUpdate().RaysCast, 3u);
    EXPECT_EQ(content.Runtime.LastUpdate().RaysRefused, 7u);
}

TEST(ParticleCollision, AContactPlaysItsEffectThroughTheSpawnQueueFacingTheSurface)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    const DataAssetHandle splash = content.Add("asset://splash.sdata", Aimed(2, 1.0f, ""));
    const DataAssetHandle spray = content.Add(
        "asset://spray.sdata",
        Aimed(1, 5.0f, R"("collides": true, "on_contact": "destroy", "contact_effect": "asset://splash.sdata")"));
    (void)Start(content, spray, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 77);
    content.Runtime.Update(content.Effects, 0.5, world.Around());
    EXPECT_EQ(content.Runtime.LastUpdate().ContactEffects, 1u);
    EXPECT_EQ(content.Runtime.PendingRequests(), 1u) << "queued like a vfx.emit, started by the next update";

    content.Runtime.Update(content.Effects, 0.0, world.Around());
    ASSERT_EQ(content.Runtime.Started().size(), 1u);
    const ParticleEffectInstance* played = content.Runtime.Find(content.Runtime.Started().front());
    ASSERT_NE(played, nullptr);
    EXPECT_EQ(content.Runtime.EffectOf(*played), splash);
    EXPECT_NEAR(played->Frame.Origin.Y, kParticleContactSeparation, 1.0e-4f);
    EXPECT_NEAR(played->Frame.Axis.Y, 1.0f, 1.0e-4f);
    EXPECT_EQ(played->Depth, 1u);
    const std::uint64_t seed = played->Seed;
    EXPECT_NE(seed, 0u);

    ParticleTestContent again;
    (void)again.Add("asset://splash.sdata", Aimed(2, 1.0f, ""));
    const DataAssetHandle replay = again.Add(
        "asset://spray.sdata",
        Aimed(1, 5.0f, R"("collides": true, "on_contact": "destroy", "contact_effect": "asset://splash.sdata")"));
    (void)Start(again, replay, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f), 77);
    again.Runtime.Update(again.Effects, 0.5, world.Around());
    again.Runtime.Update(again.Effects, 0.0, world.Around());
    ASSERT_EQ(again.Runtime.Started().size(), 1u);
    EXPECT_EQ(again.Runtime.Find(again.Runtime.Started().front())->Seed, seed) << "its seed derives from the particle's";
}

TEST(ParticleCollision, AContactEffectTakesTheColorOfTheEffectThatStruck)
{
    constexpr Vec3d kColor(1.0f, 0.2f, 0.0f);
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    (void)content.Add("asset://splash.sdata", Aimed(2, 1.0f, ""));
    const DataAssetHandle spray = content.Add(
        "asset://spray.sdata",
        Aimed(1, 5.0f, R"("collides": true, "on_contact": "destroy", "contact_effect": "asset://splash.sdata")"));
    content.Runtime.SetColor(Start(content, spray, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f)), kColor);
    content.Runtime.Update(content.Effects, 0.5, world.Around());
    content.Runtime.Update(content.Effects, 0.0, world.Around());
    ASSERT_EQ(content.Runtime.Started().size(), 1u);
    EXPECT_EQ(content.Runtime.Find(content.Runtime.Started().front())->Color, kColor);
}

TEST(ParticleCollision, ContactEffectsStopAtTheFramesLimit)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    (void)content.Add("asset://splash.sdata", Aimed(1, 1.0f, ""));
    const DataAssetHandle spray = content.Add(
        "asset://spray.sdata",
        Aimed(5, 5.0f, R"("collides": true, "on_contact": "stop", "contact_effect": "asset://splash.sdata")"));
    content.Runtime.Settings.MaxContactEffects = 2;
    (void)Start(content, spray, Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
    content.Runtime.Update(content.Effects, 0.5, world.Around());
    EXPECT_EQ(content.Runtime.LastUpdate().Collisions, 5u);
    EXPECT_EQ(content.Runtime.LastUpdate().ContactEffects, 2u) << "exactly the limit";
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedContactEffects, 3u);
    EXPECT_EQ(content.Runtime.PendingRequests(), 2u);
}

TEST(ParticleCollision, AContactEffectsOwnContactsStopAtTheDepthLimit)
{
    Surfaces world;
    world.Floor();
    ParticleTestContent content;
    // Each lands where it starts and plays the next in the chain there.
    const auto link = [](std::string_view next) {
        return Aimed(1, 0.0f,
                     next.empty() ? std::string(R"("collides": true, "on_contact": "stop")")
                                  : std::format(R"("collides": true, "on_contact": "stop", "contact_effect": "{}")", next),
                     R"(, "gravity": 1)");
    };
    (void)content.Add("asset://d.sdata", link(""));
    (void)content.Add("asset://c.sdata", link("asset://d.sdata"));
    (void)content.Add("asset://b.sdata", link("asset://c.sdata"));
    const DataAssetHandle a = content.Add("asset://a.sdata", link("asset://b.sdata"));
    (void)Start(content, a, Vec3d(0.0f, 0.5f, 0.0f), Vec3d::Up());
    std::uint32_t played = 0;
    std::uint32_t refused = 0;
    for (int frame = 0; frame < 120; ++frame)
    {
        content.Runtime.Update(content.Effects, 1.0 / 60.0, world.Around());
        played += content.Runtime.LastUpdate().ContactEffects;
        refused += content.Runtime.LastUpdate().RefusedContactEffects;
    }
    EXPECT_EQ(played, kMaxParticleEffectDepth) << "b at depth 1, c at depth 2";
    EXPECT_EQ(refused, 1u) << "d would be depth 3";
}

TEST(ParticleCollision, ALocalSpaceStartOfACollidingEffectIsRefusedAndHoldsNothing)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://c.sdata", Aimed(1, 1.0f, R"("collides": true)"));
    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = effect, .Seed = 1, .Kind = ParticleInstanceKind::Held,
                                          .Space = ParticleSimulationSpace::Local,
                                          .Anchor = { .Entity = EntityId{ 1, 1 } } }));
    content.Runtime.Update(content.Effects, 0.0);
    EXPECT_TRUE(content.Runtime.Started().empty());
    EXPECT_EQ(content.Runtime.LastUpdate().RefusedLocalCollision, 1u);
    EXPECT_EQ(content.Runtime.ResidentEffects(), 0u) << "the effect slot bound for it is let go";
}

TEST(ParticleCollision, AnEffectWhoseContactEffectsLeadBackToItIsRefusedAtLoad)
{
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / ("sencha_particle_cycle_" + std::to_string(::testing::UnitTest::GetInstance()->random_seed()));
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "effects");
    const auto write = [&](std::string_view name, std::string_view next) {
        std::ofstream(root / "effects" / std::string(name))
            << R"({ "type": "particle.effect", "version": 1, "data": )"
            << Aimed(1, 1.0f, std::format(R"("collides": true, "contact_effect": "asset://effects/{}")", next)) << " }";
    };
    write("self.sdata", "self.sdata");
    write("ping.sdata", "pong.sdata");
    write("pong.sdata", "ping.sdata");
    write("leaf.sdata", "self.sdata");
    std::ofstream(root / "effects" / "end.sdata")
        << R"({ "type": "particle.effect", "version": 1, "data": )" << Aimed(1, 1.0f, "") << " }";
    write("chain.sdata", "end.sdata");
    {
        LoggingProvider logging;
        ComponentSerializerRegistry serializers;
        RuntimeAssets assets{ logging, serializers };
        (void)ScanAssetsDirectory(root.generic_string(), assets.Registry, assets.Assets.Kinds());
        EXPECT_FALSE(assets.Assets.LoadLease("asset://effects/self.sdata", AssetType::Data)) << "names itself";
        EXPECT_FALSE(assets.Assets.LoadLease("asset://effects/ping.sdata", AssetType::Data)) << "names itself through another";
        EXPECT_FALSE(assets.Assets.LoadLease("asset://effects/leaf.sdata", AssetType::Data)) << "names a cycle";
        AssetLease chain = assets.Assets.LoadLease("asset://effects/chain.sdata", AssetType::Data);
        EXPECT_TRUE(chain) << "a chain with an end loads";
        EXPECT_TRUE(assets.DataAssets.Find("asset://effects/end.sdata").IsValid()) << "its contact effect with it";
    }
    std::filesystem::remove_all(root);
}

namespace
{
struct Totals
{
    std::uint32_t Collisions = 0;
    std::uint32_t ContactEffects = 0;
    std::uint32_t Refused = 0;
};

Totals Play(ParticleTestContent& content, const Surfaces& world, int frames)
{
    Totals totals;
    const ParticleEnvironment around = world.Around();
    for (int frame = 0; frame < frames; ++frame)
    {
        content.Runtime.Update(content.Effects, 1.0 / 60.0, around);
        const ParticleUpdateStats& update = content.Runtime.LastUpdate();
        totals.Collisions += update.Collisions;
        totals.ContactEffects += update.ContactEffects;
        totals.Refused += update.RaysRefused + update.RefusedContactEffects + update.RefusedParticles;
    }
    return totals;
}
} // namespace

// A particle that has come to rest stops turning: a quad holds its turn and a
// mesh its orientation from the step it settled in.
TEST(ParticleCollision, ARestingParticleHoldsItsTurn)
{
    Surfaces world;
    world.Floor();
    GpuStaticMesh cube;
    cube.VertexBuffer = BufferHandle{ 1, 1 };
    cube.IndexBuffer = BufferHandle{ 2, 1 };
    cube.IndexCount = 36;
    cube.LocalBounds = Aabb3d(Vec3d(-0.5f, -0.5f, -0.5f), Vec3d(0.5f, 0.5f, 0.5f));
    const ParticleMeshSource meshes{ .Find = [](std::string_view) { return StaticMeshHandle{ 1, 1 }; },
                                     .Get = [&](StaticMeshHandle) { return &cube; },
                                     .Budget = std::numeric_limits<std::uint32_t>::max() };
    ParticleTestContent content;
    const std::string spin = R"(, "size": [0.1, 0.1], "rotation": [0, 360], "spin": [300, 600])";
    (void)Start(content, content.Add("asset://quads.sdata", Aimed(4, 3.0f, R"("collides": true, "on_contact": "stop")", spin)),
                Vec3d(0.0f, 1.0f, 0.0f), Vec3d::Down());
    (void)Start(content,
                content.Add("asset://meshes.sdata",
                            Aimed(4, 3.0f, R"("collides": true, "on_contact": "stop", "render": "mesh",
                                  "mesh": "asset://meshes/dev/cube.smesh")", spin)),
                Vec3d(2.0f, 1.0f, 0.0f), Vec3d::Down());
    for (int frame = 0; frame < 30; ++frame)
        content.Runtime.Update(content.Effects, 1.0 / 60.0, world.Around());
    for (const Particle& particle : Particles(content))
        ASSERT_TRUE(particle.Resting);

    const CameraRenderData camera = ParticleTestContent::CameraLooking(Vec3d(1.0f, 3.0f, 6.0f), Vec3d(1.0f, 0.0f, 0.0f));
    ParticleExtractor extractor;
    ParticleRenderFrame settled;
    extractor.Extract(content.Runtime, camera, nullptr, std::numeric_limits<std::uint32_t>::max(), settled, meshes);
    for (int frame = 0; frame < 30; ++frame)
        content.Runtime.Update(content.Effects, 1.0 / 60.0, world.Around());
    ParticleRenderFrame later;
    extractor.Extract(content.Runtime, camera, nullptr, std::numeric_limits<std::uint32_t>::max(), later, meshes);
    ASSERT_EQ(settled.Instances.size(), 4u);
    ASSERT_EQ(settled.MeshInstances.size(), 4u);
    for (std::size_t n = 0; n < 4; ++n)
    {
        EXPECT_EQ(settled.Instances[n].EmissiveShape, later.Instances[n].EmissiveShape) << "the quad holds its turn";
        EXPECT_EQ(settled.MeshInstances[n].Rotation[0], later.MeshInstances[n].Rotation[0]) << "the mesh holds its turn";
        EXPECT_EQ(settled.MeshInstances[n].Rotation[1], later.MeshInstances[n].Rotation[1]);
    }
}

TEST(ParticleCollision, TheDemonstrationEffectsDoWhatTheyAreFor)
{
    Surfaces world;
    world.Floor();
    {
        ParticleTestContent content;
        (void)Start(content, content.AddFixture("bouncing_sparks"), Vec3d(0.0f, 0.5f, 0.0f), Vec3d::Up());
        const Totals sparks = Play(content, world, 90);
        EXPECT_GT(sparks.Collisions, 0u) << "sparks bounce";
        EXPECT_EQ(sparks.Refused, 0u);
        EXPECT_EQ(content.Runtime.ActiveEffects(), 0u) << "and die within their lifetime";
    }
    {
        ParticleTestContent content;
        (void)Start(content, content.AddFixture("settling_debris"), Vec3d(0.0f, 0.2f, 0.0f), Vec3d::Up());
        const Totals debris = Play(content, world, 180);
        EXPECT_EQ(debris.Refused, 0u);
        const ParticleColumnsView columns = content.Runtime.Blocks().Columns();
        std::size_t settled = 0;
        content.ForEachParticle([&](const ParticleEmitterView& view, std::size_t index) {
            ++settled;
            const float restLife = columns.RestAge[index] * columns.InverseLifetime[index];
            const float radius = ParticleHalfSize(view.Definition, columns.Seed[index], restLife);
            EXPECT_TRUE(columns.RestAge[index] != kParticleMoving
                        && std::abs(columns.PositionY[index] - kParticleContactSeparation - radius) < 1.0e-3f)
                << "a chip settles on the floor, neither in it nor above it";
        });
        EXPECT_GT(settled, 0u);
    }
    {
        ParticleTestContent content;
        (void)content.AddFixture("splash");
        (void)Start(content, content.AddFixture("spray"), Vec3d(0.0f, 1.0f, 0.0f), Vec3d(0.6f, 0.8f, 0.0f));
        const Totals spray = Play(content, world, 150);
        EXPECT_GT(spray.ContactEffects, 10u) << "the spray splashes where it lands";
        EXPECT_EQ(spray.Refused, 0u);
    }
    {
        ParticleTestContent content;
        const ParticleEffectHandle leaves =
            content.Hold(content.AddFixture("falling_leaves"), Vec3d(0.0f, 4.0f, 0.0f), 3);
        ASSERT_TRUE(leaves.IsValid());
        Totals fall;
        const ParticleEnvironment breeze{ .Collision = &world.Queries, .Wind = Vec3d(1.5f, 0.0f, 0.0f) };
        for (int frame = 0; frame < 600; ++frame)
        {
            content.Runtime.Admit(content.Effects);
            content.Runtime.Place(leaves, ParticleTestContent::FrameAt(Vec3d(0.0f, 4.0f, 0.0f)), 0);
            content.Runtime.Advance(content.Effects, 1.0 / 60.0, breeze);
            fall.Collisions += content.Runtime.LastUpdate().Collisions;
            fall.Refused += content.Runtime.LastUpdate().RaysRefused;
        }
        const std::vector<Particle> landed = Particles(content);
        ASSERT_FALSE(landed.empty());
        float drift = 0.0f;
        for (const Particle& leaf : landed)
            drift += leaf.Position.X;
        EXPECT_GT(drift / static_cast<float>(landed.size()), 0.5f) << "the wind carries the leaves downwind";
        EXPECT_GT(fall.Collisions, 0u) << "and they come to rest on the ground";
        EXPECT_EQ(fall.Refused, 0u);
    }
}

TEST(ParticleCollision, ContactEffectsGiveWayBeforeTheInstancesOrBlocksRunOut)
{
    Surfaces world;
    world.Floor();
    const std::string spray =
        Aimed(4, 5.0f, R"("collides": true, "on_contact": "stop", "contact_effect": "asset://splash.sdata")");
    {
        ParticleTestContent content({ .Particles = 4096, .BlockSize = 32, .Effects = 8, .SpawnRequests = 16 });
        (void)content.Add("asset://splash.sdata", Aimed(1, 1.0f, ""));
        const DataAssetHandle effect = content.Add("asset://spray.sdata", spray);
        for (int index = 0; index < 5; ++index)
            (void)Start(content, effect, Vec3d(static_cast<float>(index), 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
        content.Runtime.Update(content.Effects, 0.5, world.Around());
        EXPECT_EQ(content.Runtime.LastUpdate().ContactEffects, 1u)
            << "five of eight instances play; two are kept for what content starts, so one contact effect fits";
        EXPECT_EQ(content.Runtime.LastUpdate().RefusedContactEffects, 19u);
    }
    {
        ParticleTestContent content({ .Particles = 128, .BlockSize = 32, .Effects = 64, .SpawnRequests = 16 });
        (void)content.Add("asset://splash.sdata", Aimed(1, 1.0f, ""));
        const DataAssetHandle effect = content.Add("asset://spray.sdata", spray);
        for (int index = 0; index < 4; ++index)
            (void)Start(content, effect, Vec3d(static_cast<float>(index), 1.0f, 0.0f), Vec3d(0.0f, -1.0f, 0.0f));
        content.Runtime.Update(content.Effects, 0.5, world.Around());
        EXPECT_EQ(content.Runtime.LastUpdate().ContactEffects, 0u) << "every block is held: none is left for them";
        EXPECT_EQ(content.Runtime.LastUpdate().RefusedContactEffects, 16u);
    }
}

TEST(ParticleCollision, ReleasingNoHolderLeavesQueuedTransientRequestsAlone)
{
    ParticleTestContent content;
    const DataAssetHandle effect = content.Add("asset://burst.sdata", Aimed(1, 1.0f, ""));
    EXPECT_TRUE(content.Runtime.Enqueue({ .Effect = effect, .Seed = 1 }));
    EXPECT_EQ(content.Runtime.Release(LeaseOwner{}, World{}), 0u);
    EXPECT_EQ(content.Runtime.PendingRequests(), 1u) << "a vfx.emit or contact effect request belongs to no holder";
}
