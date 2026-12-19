// The rings a fluid's surface shows: how one spreads and dies, which a view draws, what makes them, and
// what throws a splash up.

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
#include <math/Angle.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <physics/components/RigidBody.h>
#include <projectile/ProjectileRegistration.h>
#include <render/FluidRippleMap.h>
#include <render/FluidRipples.h>
#include <render/extract/Camera.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <cmath>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace
{
constexpr float kDt = 1.0f / 60.0f;

FluidRipple Ring(float strength, const Vec3d& centre = Vec3d::Zero(), double startedAt = 0.0)
{
    return { .Centre = centre, .Radius = 0.3f, .Strength = strength, .StartedAt = startedAt };
}

CameraRenderData EyeAt(const Vec3d& position, const Quatf& rotation)
{
    CameraRenderData eye;
    eye.Position = position;
    eye.View = Transform3f{ position, rotation, Vec3d::One() }.ToMat4().AffineInverse();
    return eye;
}

// Where the map has a world point, in metres from its corner.
Vec2d PlaceOn(const FluidRippleMap& map, const Vec3d& point)
{
    const Vec4 at(point.X, point.Y, point.Z, 1.0f);
    return Vec2d(map.U.Dot(at), map.V.Dot(at)) * FluidRippleMap::kMetres;
}

// What a splash's presentation ran with.
struct Splashes
{
    std::vector<double> Strengths;

    VerbAdmission Invoke(const VerbInvocation& invocation)
    {
        double strength = 0.0;
        EXPECT_TRUE(invocation.Arguments->TryGetFloat(0, strength));
        Strengths.push_back(strength);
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
        for (const float x : { -5.0f, 5.0f })
        {
            const EntityId pool = Place(Vec3d(x, -2.0f, 0.0f));
            Entities.AddComponent(pool, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(5.0f, 2.0f, 5.0f)), .IsTrigger = true });
            Entities.AddComponent(pool, FluidVolume{ .SplashCue = splash });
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

    [[nodiscard]] std::span<const FluidRipple> Rings() const
    {
        const FluidRipples* ripples = Entities.TryGetResource<FluidRipples>();
        return ripples != nullptr ? ripples->All() : std::span<const FluidRipple>{};
    }
};
} // namespace

TEST(FluidRipples, ARingSpreadsAndLowersUntilItIsSpent)
{
    const FluidRipple ring = Ring(0.8f);
    FluidRippleShape last = ShapeAt(ring, 0.0);
    for (double seconds = 0.25; StrengthLeft(ring, seconds) > 0.0f; seconds += 0.25)
    {
        const FluidRippleShape now = ShapeAt(ring, seconds);
        EXPECT_GT(now.Front, last.Front);
        EXPECT_LT(now.Slope, last.Slope);
        last = now;
    }
    EXPECT_EQ(ShapeAt(ring, 10.0).Slope, 0.0f);
    EXPECT_GT(StrengthLeft(ring, 1.0), StrengthLeft(Ring(0.2f), 1.0)) << "a harder one outlasts a weaker";
}

TEST(FluidRipples, PastItsCapacityTheWeakestGoes)
{
    FluidRipples ripples;
    for (std::size_t index = 0; index < FluidRipples::kCapacity; ++index)
        ripples.Add(Ring(index == 7 ? 0.1f : 0.5f), 0.0);
    ripples.Add(Ring(0.05f), 0.0);
    EXPECT_EQ(ripples.All().size(), FluidRipples::kCapacity);
    EXPECT_EQ(ripples.All()[7].Strength, 0.1f) << "one weaker than all of them is not kept";
    ripples.Add(Ring(0.9f), 0.0);
    EXPECT_EQ(ripples.All().size(), FluidRipples::kCapacity);
    EXPECT_EQ(ripples.All()[7].Strength, 0.9f);
    ripples.Add(Ring(0.5f, Vec3d::Zero(), 20.0), 20.0);
    EXPECT_EQ(ripples.All().size(), 1u) << "the spent ones made room";
}

TEST(FluidRippleMap, ItHoldsTheRingsThatReachItWhereTheyStand)
{
    const std::vector<FluidRipple> ripples{ Ring(0.5f, Vec3d(3.0f, 2.0f, -5.0f)), Ring(0.5f, Vec3d(200.0f, 0.0f, 0.0f)),
                                            Ring(0.5f, Vec3d::Zero(), -20.0) };
    FluidRippleMap map;
    map.LayOut(ripples, EyeAt(Vec3d(0.0f, 1.0f, 0.0f), Quatf::Identity()), Vec3d::Up());
    ASSERT_EQ(map.Rings.size(), 1u) << "the one out of reach and the one spent are not drawn";
    const Vec2d place = PlaceOn(map, ripples[0].Centre);
    EXPECT_NEAR(map.Rings[0].CentreU, place.X, 1e-3f);
    EXPECT_NEAR(map.Rings[0].CentreV, place.Y, 1e-3f);
}

TEST(FluidRippleMap, ItsMiddleLiesAheadOfTheEyeAndUnderOneThatLooksDown)
{
    const float half = 0.5f * FluidRippleMap::kMetres;
    const float texel = FluidRippleMap::kMetres / static_cast<float>(FluidRippleMap::kTexels);
    const Vec3d position(7.0f, 10.0f, 4.0f);
    FluidRippleMap map;
    map.LayOut({}, EyeAt(position, Quatf::Identity()), Vec3d::Up());
    const Vec2d ahead = PlaceOn(map, position + Vec3d::Forward() * FluidRippleMap::kAheadMetres);
    EXPECT_NEAR(ahead.X, half, texel * 1.01f);
    EXPECT_NEAR(ahead.Y, half, texel * 1.01f);

    map.LayOut({}, EyeAt(position, Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(-90.0f))), Vec3d::Up());
    const Vec2d under = PlaceOn(map, position);
    EXPECT_NEAR(under.X, half, texel * 1.01f);
    EXPECT_NEAR(under.Y, half, texel * 1.01f);
}

TEST(FluidRippleMap, ItMovesByWholeTexelsSoRingsDoNotShimmer)
{
    const float texel = FluidRippleMap::kMetres / static_cast<float>(FluidRippleMap::kTexels);
    const Vec3d point(1.0f, 0.0f, -2.0f);
    FluidRippleMap before;
    before.LayOut({}, EyeAt(Vec3d::Zero(), Quatf::Identity()), Vec3d::Up());
    FluidRippleMap after;
    after.LayOut({}, EyeAt(Vec3d(0.33f, 0.0f, -0.71f), Quatf::Identity()), Vec3d::Up());
    const Vec2d moved = (PlaceOn(after, point) - PlaceOn(before, point)) / texel;
    EXPECT_NEAR(moved.X, std::round(moved.X), 0.02f);
    EXPECT_NEAR(moved.Y, std::round(moved.Y), 0.02f);
    EXPECT_NE(std::round(moved.X), 0.0f);
}

TEST(FluidDisturbances, AProjectileRingsTheSurfaceOnceWhereItGoesIn)
{
    Pools pools;
    const EntityId bolt = pools.Bolt(Vec3d(2.0f, 1.0f, 0.0f));
    pools.MoveTo(bolt, Vec3d(2.0f, 0.4f, 0.0f));
    EXPECT_TRUE(pools.Rings().empty());
    pools.MoveTo(bolt, Vec3d(2.0f, -0.4f, 0.0f));
    ASSERT_EQ(pools.Rings().size(), 1u);
    EXPECT_NEAR(pools.Rings()[0].Centre.Y, 0.0f, 1e-4f);
    pools.MoveTo(bolt, Vec3d(2.0f, -1.2f, 0.0f));
    EXPECT_EQ(pools.Rings().size(), 1u);
}

TEST(FluidDisturbances, VolumesJoinedIntoOnePoolRingOnce)
{
    Pools pools;
    const EntityId bolt = pools.Bolt(Vec3d(0.0f, 0.4f, 0.0f));
    pools.MoveTo(bolt, Vec3d(0.0f, -0.4f, 0.0f));
    EXPECT_EQ(pools.Rings().size(), 1u);
}

TEST(FluidDisturbances, NothingRingsBesideThePoolOrWhenItWasPutThere)
{
    Pools pools;
    const EntityId bolt = pools.Bolt(Vec3d(0.0f, 0.4f, 9.0f));
    pools.MoveTo(bolt, Vec3d(0.0f, -0.4f, 9.0f));
    EXPECT_TRUE(pools.Rings().empty());

    RequestTransformHistorySnap(pools.Entities, bolt);
    pools.MoveTo(bolt, Vec3d(0.0f, 0.4f, 0.0f));
    RequestTransformHistorySnap(pools.Entities, bolt);
    pools.MoveTo(bolt, Vec3d(0.0f, -0.4f, 0.0f));
    EXPECT_TRUE(pools.Rings().empty());
}

TEST(FluidDisturbances, ASwimmerKeepsRingingAndAFloatingCrateAtRestDoesNot)
{
    Pools pools;
    const EntityId crate = pools.Drawn(Vec3d(-3.0f, 0.0f, 0.0f));
    pools.Entities.AddComponent(crate, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(0.5f, 0.5f, 0.5f)) });
    pools.Entities.AddComponent(crate, RigidBody{ .Mass = 20.0f });
    for (int tick = 0; tick < 60; ++tick)
        pools.MoveTo(crate, Vec3d(-3.0f, 0.0f, 0.0f));
    EXPECT_TRUE(pools.Rings().empty());

    const EntityId swimmer = pools.Drawn(Vec3d(3.0f, -0.6f, 0.0f));
    pools.Entities.AddComponent(swimmer, CharacterController{});
    for (int tick = 0; tick < 30; ++tick)
        pools.MoveTo(swimmer, Vec3d(3.0f, -0.6f, 0.0f));
    ASSERT_FALSE(pools.Rings().empty());
    const float still = pools.Rings().back().Strength;
    for (int tick = 1; tick <= 30; ++tick)
        pools.MoveTo(swimmer, Vec3d(3.0f, -0.6f, 0.05f * static_cast<float>(tick)));
    EXPECT_GT(pools.Rings().back().Strength, still);
}

TEST(FluidDisturbances, WhatGoesInFastThrowsASplashAndWhatIsLoweredInDoesNot)
{
    Pools pools;
    const EntityId fast = pools.Bolt(Vec3d(2.0f, 0.4f, 0.0f));
    pools.MoveTo(fast, Vec3d(2.0f, -0.4f, 0.0f));
    ASSERT_EQ(pools.Thrown.Strengths.size(), 1u);
    EXPECT_FLOAT_EQ(static_cast<float>(pools.Thrown.Strengths[0]), pools.Rings()[0].Strength);

    const EntityId lowered = pools.Bolt(Vec3d(-2.0f, 0.055f, 0.0f));
    pools.MoveTo(lowered, Vec3d(-2.0f, 0.045f, 0.0f));
    EXPECT_EQ(pools.Thrown.Strengths.size(), 1u);
}
