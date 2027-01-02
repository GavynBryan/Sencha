// What moving things do to a fluid's surface as it is presented: what makes a ring, and what throws a
// splash up.

#include "../physics/LimbedBody.h"

#include <gtest/gtest.h>

#include <abilities/CuePresentationData.h>
#include <abilities/CuePresentationLibrary.h>
#include <app/FluidDisturbanceSystem.h>
#include <app/GameContexts.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonParser.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileRegistration.h>
#include <render/FluidImpulses.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr float kDt = 1.0f / 60.0f;

// What a splash's presentation ran with.
struct Splashes
{
    std::vector<double> Strengths;
    std::vector<std::optional<GravityFrame>> GravityFrames;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        double strength = 0.0;
        EXPECT_TRUE(invocation.Arguments->TryGetFloat(0, strength));
        Strengths.push_back(strength);
        GravityFrames.push_back(invocation.GravityFrame != nullptr ? std::optional(*invocation.GravityFrame) : std::nullopt);
        return VerbAdmission::Accepted;
    }
};

// Pools whose surface is at height 0, side by side along x, and what moves through them.
struct Pools
{
    World Entities;
    PhysicsWorld Physics;
    RigidBodyBinding Bodies{ Physics };
    StoragePartitionSet Partitions;
    std::unique_ptr<VerbDispatcher> Verbs;
    Splashes Thrown;
    VerbBindingToken Throwing;
    std::unique_ptr<FluidDisturbanceSystem> System;
    std::vector<EntityId> Volumes;
    std::uint64_t Tick = 0;

    Pools()
    {
        const GameplayTagId splash = PresentSplashes();
        Partitions.Add(StoragePartitionId::Default());
        Entities.RegisterComponent<LocalTransform>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        RegisterPhysicsComponents(Entities);
        Entities.RegisterComponent<Projectile>();
        Entities.RegisterComponent<ProjectileFlight>();
        Entities.RegisterComponent<GravityFrame>();
        for (const float x : { -5.0f, 5.0f })
        {
            const EntityId pool = Place(Vec3d(x, -2.0f, 0.0f));
            Entities.AddComponent(pool, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(5.0f, 2.0f, 5.0f)), .IsTrigger = true });
            Entities.AddComponent(pool, FluidVolume{ .SplashCue = splash });
            Volumes.push_back(pool);
        }
        Bodies.SyncToPhysics(Entities, Partitions, kDt);
    }

    // The volumes' splash cue, whose presentation is noted in Thrown.
    GameplayTagId PresentSplashes()
    {
        InstallAuthoredVocabulary(Entities);
        const GameplayTagId cue = *Entities.AddResource<GameplayTagRegistry>().RegisterTag("cue.splash");
        VerbRegistrationScope scope(*FindVerbRegistry(Entities), "test");
        VerbDefinition throwUp;
        throwUp.Name = "test.throw_up";
        throwUp.Scope = AuthoredScope::Cosmetic;
        throwUp.Prediction = AuthoredPrediction::Presentation;
        throwUp.Arguments.Children = { MakeDataField(DataFieldKind::Float, "scale", "Scale") };
        EXPECT_TRUE(scope.Declare(std::move(throwUp)));
        EXPECT_TRUE(scope.Commit());

        CuePresentationDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<std::string> errors;
        EXPECT_TRUE(CompileCuePresentation(*JsonParse(R"({ "cues": [ { "key": "splash", "cue": "cue.splash", "once": [
            { "verb": "test.throw_up", "arguments": { "scale": { "port": "strength" } } } ] } ] })"),
                                           declaration, dependencies, errors));
        Entities.AddResource<CuePresentationLibrary>().Declare("asset://splash.sdata", declaration, Entities, errors);
        EXPECT_TRUE(errors.empty()) << (errors.empty() ? "" : errors.front());

        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(Entities));
        Throwing = Verbs->Bind(Verbs->Registry().Find("test.throw_up"), Thrown);
        System = std::make_unique<FluidDisturbanceSystem>(Physics, *Verbs);
        return cue;
    }

    static Transform3f At(const Vec3d& position) { return { position, Quatf::Identity(), Vec3d::One() }; }

    EntityId Place(const Vec3d& position)
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent(entity, LocalTransform{ At(position) });
        Entities.AddComponent(entity, WorldTransform{ At(position) });
        return entity;
    }

    EntityId Drawn(const Vec3d& position)
    {
        const EntityId entity = Place(position);
        Entities.AddComponent(entity, WorldTransformHistory{ .Previous = At(position), .Current = At(position), .State = HistoryState::Steady });
        return entity;
    }

    EntityId Bolt(const Vec3d& position)
    {
        const EntityId bolt = Drawn(position);
        Projectile projectile;
        projectile.Radius = 0.05f;
        Entities.AddComponent(bolt, projectile);
        Entities.AddComponent(bolt, ProjectileFlight{});
        return bolt;
    }

    // One tick in which `entity` moves to `position`, as the frame runs it.
    void MoveTo(EntityId entity, const Vec3d& position)
    {
        Entities.TryGet<WorldTransform>(entity)->Value = At(position);
        EngineConfig config;
        RuntimeFrameLoop loop;
        PostFixedContext ctx{ .Config = config, .Runtime = loop, .Time = { .DeltaSeconds = kDt, .TickIndex = Tick++ },
                              .Entities = Entities, .Partitions = Partitions };
        System->PostFixed(ctx);
        CaptureWorldTransformHistory(Entities, Partitions, false);
    }

    [[nodiscard]] std::span<const FluidImpulse> Impulses() const
    {
        const FluidImpulses* impulses = Entities.TryGetResource<FluidImpulses>();
        return impulses != nullptr ? impulses->All() : std::span<const FluidImpulse>{};
    }
};
} // namespace

TEST(FluidDisturbanceSystem, AProjectileRingsTheSurfaceOnceWhereItGoesIn)
{
    Pools pools;
    const EntityId bolt = pools.Bolt(Vec3d(2.0f, 1.0f, 0.0f));
    pools.MoveTo(bolt, Vec3d(2.0f, 0.4f, 0.0f));
    EXPECT_TRUE(pools.Impulses().empty());
    pools.MoveTo(bolt, Vec3d(2.0f, -0.4f, 0.0f));
    ASSERT_EQ(pools.Impulses().size(), 1u);
    EXPECT_NEAR(pools.Impulses()[0].Centre.Y, 0.0f, 1e-4f);
    pools.MoveTo(bolt, Vec3d(2.0f, -1.2f, 0.0f));
    EXPECT_EQ(pools.Impulses().size(), 1u);
}

TEST(FluidDisturbanceSystem, VolumesJoinedIntoOnePoolRingOnce)
{
    Pools pools;
    const EntityId bolt = pools.Bolt(Vec3d(0.0f, 0.4f, 0.0f));
    pools.MoveTo(bolt, Vec3d(0.0f, -0.4f, 0.0f));
    EXPECT_EQ(pools.Impulses().size(), 1u);
}

TEST(FluidDisturbanceSystem, NothingRingsBesideThePoolOrWhenItWasPutThere)
{
    Pools pools;
    const EntityId bolt = pools.Bolt(Vec3d(0.0f, 0.4f, 9.0f));
    pools.MoveTo(bolt, Vec3d(0.0f, -0.4f, 9.0f));
    EXPECT_TRUE(pools.Impulses().empty());

    RequestTransformHistorySnap(pools.Entities, bolt);
    pools.MoveTo(bolt, Vec3d(0.0f, 0.4f, 0.0f));
    RequestTransformHistorySnap(pools.Entities, bolt);
    pools.MoveTo(bolt, Vec3d(0.0f, -0.4f, 0.0f));
    EXPECT_TRUE(pools.Impulses().empty());
}

TEST(FluidDisturbanceSystem, ASwimmerKeepsRingingAndAFloatingCrateAtRestDoesNot)
{
    Pools pools;
    const EntityId crate = pools.Drawn(Vec3d(-3.0f, 0.0f, 0.0f));
    pools.Entities.AddComponent(crate, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });
    pools.Entities.AddComponent(crate, RigidBody{ .Mass = 20.0f });
    for (int tick = 0; tick < 60; ++tick)
        pools.MoveTo(crate, Vec3d(-3.0f, 0.0f, 0.0f));
    EXPECT_TRUE(pools.Impulses().empty());

    const EntityId swimmer = pools.Drawn(Vec3d(3.0f, -0.6f, 0.0f));
    pools.Entities.AddComponent(swimmer, CharacterController{});
    for (int tick = 0; tick < 30; ++tick)
        pools.MoveTo(swimmer, Vec3d(3.0f, -0.6f, 0.0f));
    ASSERT_FALSE(pools.Impulses().empty());
    const float still = pools.Impulses().back().Strength;
    for (int tick = 1; tick <= 30; ++tick)
        pools.MoveTo(swimmer, Vec3d(3.0f, -0.6f, 0.05f * static_cast<float>(tick)));
    EXPECT_GT(pools.Impulses().back().Strength, still);
}

TEST(FluidDisturbanceSystem, WhatGoesInFastThrowsASplashAndWhatIsLoweredInDoesNot)
{
    Pools pools;
    const EntityId fast = pools.Bolt(Vec3d(2.0f, 0.4f, 0.0f));
    pools.MoveTo(fast, Vec3d(2.0f, -0.4f, 0.0f));
    ASSERT_EQ(pools.Thrown.Strengths.size(), 1u);
    EXPECT_FLOAT_EQ(static_cast<float>(pools.Thrown.Strengths[0]), pools.Impulses()[0].Strength);

    const EntityId lowered = pools.Bolt(Vec3d(-2.0f, 0.055f, 0.0f));
    pools.MoveTo(lowered, Vec3d(-2.0f, 0.045f, 0.0f));
    EXPECT_EQ(pools.Thrown.Strengths.size(), 1u);
}

// The water that is thrown up falls back to where water lies, whichever way what went in was falling.
TEST(FluidDisturbanceSystem, ASplashFallsAsTheWorldDoesWhateverMadeIt)
{
    Pools pools;
    const EntityId fast = pools.Bolt(Vec3d(2.0f, 0.4f, 0.0f));
    pools.Entities.AddComponent<GravityFrame>(
        fast, GravityFrame{ *CanonicalGravityFrame(Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, 90.0f))) });
    pools.MoveTo(fast, Vec3d(2.0f, -0.4f, 0.0f));
    ASSERT_EQ(pools.Thrown.GravityFrames.size(), 1u);
    ASSERT_TRUE(pools.Thrown.GravityFrames[0].has_value());
    EXPECT_TRUE(FallsAsTheWorldDoes(*pools.Thrown.GravityFrames[0]));
}

TEST(FluidDisturbanceSystem, ASplashIsOfTheFluidItIsInWhereTwoMeetAtOneLevel)
{
    Pools pools;
    pools.Entities.TryGet<FluidVolume>(pools.Volumes[0])->SplashCue = {};
    const EntityId there = pools.Bolt(Vec3d(2.0f, 0.4f, 0.0f));
    pools.MoveTo(there, Vec3d(2.0f, -0.4f, 0.0f));
    EXPECT_EQ(pools.Thrown.Strengths.size(), 1u);
    const EntityId here = pools.Bolt(Vec3d(-2.0f, 0.4f, 0.0f));
    pools.MoveTo(here, Vec3d(-2.0f, -0.4f, 0.0f));
    EXPECT_EQ(pools.Thrown.Strengths.size(), 1u) << "this one has no cue";
}

TEST(FluidDisturbanceSystem, ABodyThatAuthorsNoMassWeighsWhatTheSimulationGivesIt)
{
    const auto strengthOf = [](float authored) {
        Pools pools;
        const EntityId crate = pools.Drawn(Vec3d(2.0f, 1.0f, 0.0f));
        pools.Entities.AddComponent(crate, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(0.1f, 0.5f, 0.1f)) });
        pools.Entities.AddComponent(crate, RigidBody{ .Mass = authored });
        pools.Bodies.SyncToPhysics(pools.Entities, pools.Partitions, kDt);
        const float simulated =
            pools.Physics.GetMassProperties(pools.Entities.TryGet<PhysicsBodyLink>(crate)->Body).Mass;
        pools.MoveTo(crate, Vec3d(2.0f, 0.4f, 0.0f));
        return std::pair(pools.Impulses()[0].Strength, simulated);
    };
    const auto [unauthored, simulated] = strengthOf(0.0f);
    EXPECT_FLOAT_EQ(unauthored, strengthOf(simulated).first);
}

TEST(FluidDisturbanceSystem, AGroupWeighsWhatAllOfItDoes)
{
    const auto strengthOf = [](float authored, float ofLimb) {
        Pools pools;
        const EntityId crate = pools.Drawn(Vec3d(2.0f, 1.0f, 0.0f));
        pools.Entities.AddComponent(crate, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(0.1f, 0.5f, 0.1f)) });
        pools.Entities.AddComponent(crate, RigidBody{ .Mass = authored });
        pools.Bodies.SyncToPhysics(pools.Entities, pools.Partitions, kDt);
        const std::array limbs{ Limb{ .At = Vec3d(0.3f, 0.0f, 0.0f), .Mass = ofLimb } };
        if (ofLimb > 0.0f)
            (void)GiveLimbs(pools.Physics, pools.Entities.TryGet<PhysicsBodyLink>(crate)->Body, limbs);
        pools.MoveTo(crate, Vec3d(2.0f, 0.4f, 0.0f));
        return pools.Impulses()[0].Strength;
    };
    EXPECT_FLOAT_EQ(strengthOf(4.0f, 2.0f), strengthOf(6.0f, 0.0f));
    EXPECT_GT(strengthOf(0.0f, 20.0f), strengthOf(0.0f, 0.0f)) << "and where the simulation weighs its leader";
}
