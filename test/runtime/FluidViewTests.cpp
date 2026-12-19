// What fluid does to a view: the presented eye kept to one side of its surface, and the look held
// while that eye is inside it.

#include <gtest/gtest.h>

#include <app/FluidViewSystem.h>
#include <app/GameContexts.h>
#include <camera/CameraClearance.h>
#include <camera/CameraEffects.h>
#include <camera/CameraShake.h>
#include <camera/FluidClearance.h>
#include <camera/PresentedFrame.h>
#include <components/CameraComponent.h>
#include <core/console/ConsoleRegistry.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <render/post/EnginePostEffects.h>
#include <render/post/PostEffectContributions.h>
#include <render/post/SubmergedEffect.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/transform/TransformComponents.h>

#include <cmath>

namespace
{
// One pool, 10 m square and 4 m deep, its surface at height 0, and a camera.
struct Pool
{
    World Entities;
    PhysicsWorld Physics;
    RigidBodyBinding Bodies{ Physics };
    StoragePartitionSet Partitions;
    EntityId Fluid;
    EntityId Camera;

    Pool()
    {
        Partitions.Add(StoragePartitionId::Default());
        Entities.RegisterComponent<LocalTransform>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<CameraComponent>();
        Entities.RegisterComponent<CameraClearance>();
        RegisterPhysicsComponents(Entities);

        Fluid = Entities.CreateEntity();
        Entities.AddComponent(Fluid, LocalTransform{ At(Vec3d(0.0f, -2.0f, 0.0f)) });
        Entities.AddComponent(Fluid, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(5.0f, 2.0f, 5.0f)),
                                               .IsTrigger = true });
        Entities.AddComponent(Fluid, FluidVolume{ .FogColor = Vec3d(0.1f, 0.2f, 0.3f),
                                                  .FogDensity = 0.4f,
                                                  .Ripple = 0.01f });
        Camera = Entities.CreateEntity();
        Entities.AddComponent(Camera, LocalTransform{});
        Entities.AddComponent(Camera, WorldTransform{});
        Entities.AddComponent(Camera, CameraComponent{});
        Bodies.SyncToPhysics(Entities, Partitions, 1.0f / 60.0f);
    }

    static Transform3f At(const Vec3d& position) { return Transform3f{ position, Quatf::Identity(), Vec3d::One() }; }

    [[nodiscard]] float Clearance() const { return NearPlaneClearance(CameraComponent{}, CameraComponent{}.FovYRadians); }

    // Where the eye is drawn when the camera policy places it at `eye`, watching `subject`.
    float DrawnHeight(const Vec3d& eye, const Vec3d& subject)
    {
        KeepEyeClearOfFluid(Entities, PhysicsQueries(Physics), Camera, eye, subject);
        Entities.TryGet<LocalTransform>(Camera)->Value = At(eye);
        return ResolvePresentedFrame(Entities, Camera, RenderExtent{ 1280, 720 }, {}).View.Pose.Position.Y;
    }
    float DrawnHeight(float height) { return DrawnHeight(Vec3d(0.0f, height, 0.0f), Vec3d(0.0f, height, 0.0f)); }
};

// The system over one pool, and what it holds for a frame drawn from a given eye.
struct Views
{
    Pool Water;
    PostEffectCatalog Effects;
    ConsoleRegistry Console;
    std::optional<FluidViewSystem> System;

    Views()
    {
        RegisterEnginePostEffects(Effects);
        System.emplace(Water.Physics, Effects, Console);
    }

    std::optional<PostEffectFrameEntry> Show(const PresentedFrame& frame)
    {
        EngineConfig config;
        RuntimeFrameLoop loop;
        PresentationUpdateContext ctx{ .Config = config, .Runtime = loop, .Presentation = {}, .Frame = frame,
                                       .Entities = Water.Entities, .Partitions = Water.Partitions };
        System->PresentationUpdate(ctx);
        PostEffectFrame shown;
        ExtractPostEffects(Water.Entities, frame.Camera, Effects, 0.0f, shown);
        return shown.Entries.empty() ? std::nullopt : std::optional(shown.Entries.front());
    }

    [[nodiscard]] PresentedFrame DrawnFrom(const Transform3f& eye) const
    {
        PresentedFrame frame;
        frame.Valid = true;
        frame.Camera = Water.Camera;
        frame.View.Pose = eye;
        return frame;
    }
};
} // namespace

TEST(FluidClearance, TheNearPlaneStaysOnTheEyesSideHoweverTheCameraIsPitched)
{
    const CameraComponent camera;
    const float clearance = NearPlaneClearance(camera, camera.FovYRadians);
    const float halfHeight = camera.NearPlane * std::tan(camera.FovYRadians * 0.5f);
    for (int degrees = -90; degrees <= 90; ++degrees)
    {
        const float pitch = ToRadians(static_cast<float>(degrees));
        const float highestEdge = camera.NearPlane * std::sin(pitch) + halfHeight * std::cos(pitch);
        EXPECT_GT(clearance, highestEdge) << degrees;
    }
    EXPECT_LT(clearance, 0.15f);
}

TEST(FluidClearance, AnEyeSinkingAndRisingIsNeverDrawnAcrossTheSurfaceAndChangesSidesOnceEachWay)
{
    Pool pool;
    const float clearance = pool.Clearance();
    int changes = 0;
    bool above = true;
    const auto step = [&](float height) {
        const float drawn = pool.DrawnHeight(height);
        EXPECT_GE(std::abs(drawn), clearance - 1e-4f) << height;
        EXPECT_LE(std::abs(drawn - height), 2.0f * clearance + 1e-4f) << height;
        changes += (drawn > 0.0f) != above ? 1 : 0;
        above = drawn > 0.0f;
    };
    for (float height = 1.0f; height > -1.0f; height -= 0.01f)
        step(height);
    EXPECT_EQ(changes, 1);
    for (float height = -1.0f; height < 1.0f; height += 0.01f)
        step(height);
    EXPECT_EQ(changes, 2);
}

TEST(FluidClearance, AnEyeBobbingAtTheSurfaceStaysOnTheSideItWasOn)
{
    Pool pool;
    (void)pool.DrawnHeight(0.5f);
    for (const float height : { 0.05f, -0.05f, 0.1f, -0.1f })
        EXPECT_GT(pool.DrawnHeight(height), 0.0f) << height;
    (void)pool.DrawnHeight(-0.5f);
    for (const float height : { -0.05f, 0.05f, -0.1f, 0.1f })
        EXPECT_LT(pool.DrawnHeight(height), 0.0f) << height;
}

TEST(FluidClearance, AnEyeOnABoomGoesUnderOnlyOnceWhatItWatchesHas)
{
    Pool pool;
    const Vec3d eye(0.0f, -1.0f, 3.0f);
    EXPECT_NEAR(pool.DrawnHeight(eye, Vec3d(0.0f, 1.0f, 0.0f)), pool.Clearance(), 1e-4f);
    EXPECT_FLOAT_EQ(pool.DrawnHeight(eye, Vec3d(0.0f, -1.0f, 0.0f)), -1.0f);
    EXPECT_FLOAT_EQ(pool.DrawnHeight(Vec3d(0.0f, 2.0f, 3.0f), Vec3d(0.0f, -1.0f, 0.0f)), 2.0f)
        << "and stays out when its boom ends over the surface";
}

TEST(FluidClearance, AShakeCannotCarryTheEyeUnder)
{
    Pool pool;
    CameraShakeProfile down;
    down.Kick.Translation = Vec3d(0.0f, -0.5f, 0.0f);
    down.Envelope = { .Attack = 0.0f, .Hold = 10.0f, .Release = 0.1f };
    const FixedSimulationLoop clock;
    const CameraEffectClock now = CameraEffectClock::At(clock, 0.0);
    pool.Entities.AddResource<CameraShakeState>().Start({ .Timing = CameraEffectTiming::Once(down.Envelope, now.Tick, {}),
                                                          .Profile = down,
                                                          .Scale = 1.0f,
                                                          .Seed = 1,
                                                          .Point = std::nullopt },
                                                        now);
    PresentCameraEffects(pool.Entities, pool.Camera, clock, 0.0);
    EXPECT_LT(pool.DrawnHeight(2.0f), 1.8f) << "the shake moves an eye with room to move";

    EXPECT_NEAR(pool.DrawnHeight(0.3f), pool.Clearance(), 1e-4f);
    const PresentedFrame frame = ResolvePresentedFrame(pool.Entities, pool.Camera, RenderExtent{ 1280, 720 }, {});
    EXPECT_NEAR((frame.Placed * frame.View.Offset).Position.Y, frame.View.Pose.Position.Y, 1e-4f)
        << "what the view holds moves with it";
}

TEST(FluidClearance, AwayFromFluidNothingHoldsTheEye)
{
    Pool pool;
    (void)pool.DrawnHeight(0.05f);
    const Vec3d beside(20.0f, 0.05f, 0.0f);
    EXPECT_FLOAT_EQ(pool.DrawnHeight(beside, beside), 0.05f);
}

TEST(FluidView, HoldsNothingWhileTheEyeIsDry)
{
    Views views;
    EXPECT_FALSE(views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, 0.5f, 0.0f)))).has_value());
    EXPECT_FALSE(views.Show(PresentedFrame{}).has_value());
}

TEST(FluidView, HoldsTheVolumesLookWhileTheEyeIsUnderAndLetsGoAfter)
{
    Views views;
    const Quatf onItsSide = Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(90.0f));
    const std::optional<PostEffectFrameEntry> under =
        views.Show(views.DrawnFrom(Transform3f{ Vec3d(0.0f, -1.5f, 0.0f), onItsSide, Vec3d::One() }));
    ASSERT_TRUE(under.has_value());
    EXPECT_EQ(under->Effect, views.Effects.Find(kSubmergedEffectName));
    EXPECT_EQ(under->Weight, 1.0f);
    const Vec3d up = onItsSide.Inverse().RotateVector(Vec3d::Up());
    const std::array<float, 9> expected{ 0.1f, 0.2f, 0.3f, 0.4f, up.X, up.Y, up.Z, 1.5f, 0.01f };
    for (std::size_t i = 0; i < expected.size(); ++i)
        EXPECT_NEAR(under->Params[i], expected[i], 1e-5f) << i;

    EXPECT_FALSE(views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, 0.5f, 0.0f)))).has_value());
}

TEST(FluidView, TheEyeThatCountsIsTheOneDrawnFromNotTheCamera)
{
    Views views;
    PresentedFrame frame = views.DrawnFrom(Pool::At(Vec3d(0.0f, -1.0f, 0.0f)));
    frame.Placed = Pool::At(Vec3d(50.0f, 5.0f, 0.0f));
    EXPECT_TRUE(views.Show(frame).has_value()) << "carried through a link into the pool";
    std::swap(frame.Placed, frame.View.Pose);
    EXPECT_FALSE(views.Show(frame).has_value()) << "carried out of it";
}

TEST(FluidView, ReducedFlashingStillsTheSway)
{
    Views views;
    views.Console.RegisterCVar({ .Name = "render.reduced_flashing",
                                 .Owner = "test",
                                 .Type = CVarType::Bool,
                                 .DefaultValue = true,
                                 .CurrentValue = true });
    const std::optional<PostEffectFrameEntry> under = views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, -1.0f, 0.0f))));
    ASSERT_TRUE(under.has_value());
    EXPECT_EQ(under->Params[8], 0.0f);
}
