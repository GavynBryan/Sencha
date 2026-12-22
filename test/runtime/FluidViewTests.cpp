// What fluid does to a view: the presented eye kept to one side of its surface, and the look held
// while that eye is inside it.

#include <gtest/gtest.h>

#include <app/FluidViewSystem.h>
#include <app/GameContexts.h>
#include <audio/MixState.h>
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
#include <presentation/DataAssetHolds.h>
#include <render/post/EnginePostEffects.h>
#include <render/post/FluidFilmEffect.h>
#include <render/post/PostEffectContributions.h>
#include <render/post/SubmergedEffect.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>
#include <cmath>
#include <vector>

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

    static constexpr RenderExtent kWindow{ 1280, 720 };

    // How far off the surface an eye looking level is kept.
    [[nodiscard]] static float Clearance()
    {
        return NearPlaneReach(CameraComponent{}, CameraComponent{}.FovYRadians, AspectOf(kWindow), Quatf::Identity(),
                              Vec3d::Up());
    }
    [[nodiscard]] static float AspectOf(RenderExtent window)
    {
        return static_cast<float>(window.Width) / static_cast<float>(window.Height);
    }

    // Where the eye is drawn when the camera policy places it at `eye`, watching `subject`.
    float DrawnHeight(const Vec3d& eye, const Vec3d& subject)
    {
        KeepEyeClearOfFluid(Entities, PhysicsQueries(Physics), Camera, eye, subject);
        Entities.TryGet<LocalTransform>(Camera)->Value = At(eye);
        return ResolvePresentedFrame(Entities, Camera, kWindow, {}).View.Pose.Position.Y;
    }
    float DrawnHeight(float height) { return DrawnHeight(Vec3d(0.0f, height, 0.0f), Vec3d(0.0f, height, 0.0f)); }
};

// What the volume names is passed on and not looked at, so nothing has to be loaded.
constexpr DataAssetHandle kAnyMix{ .Index = 1, .Generation = 1 };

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

    std::optional<PostEffectFrameEntry> Show(const PresentedFrame& frame, double seconds = 0.0)
    {
        EngineConfig config;
        RuntimeFrameLoop loop;
        PresentationUpdateContext ctx{ .Config = config, .Runtime = loop, .Presentation = { .SimulationSeconds = seconds },
                                       .Frame = frame, .Entities = Water.Entities, .Partitions = Water.Partitions };
        System->PresentationUpdate(ctx);
        return Held(kSubmergedEffectName);
    }

    // What the last frame shown holds of an effect.
    [[nodiscard]] std::optional<PostEffectFrameEntry> Held(std::string_view effect) const
    {
        PostEffectFrame shown;
        ExtractPostEffects(Water.Entities, Water.Camera, Effects, 0.0f, shown);
        const auto found = std::ranges::find(shown.Entries, Effects.Find(effect), &PostEffectFrameEntry::Effect);
        return found != shown.Entries.end() ? std::optional(*found) : std::nullopt;
    }

    [[nodiscard]] std::vector<DataAssetHandle> HeldMixes() const
    {
        std::vector<DataAssetHandle> held;
        ForEachDataAssetHeld<MixState>(
            Water.Entities, [&](DataAssetHandle state, const std::vector<DataAssetHold>&) { held.push_back(state); });
        return held;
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

TEST(FluidClearance, TheNearPlaneReachesJustToItsFurthestCornerHoweverTheCameraIsTurned)
{
    const CameraComponent camera;
    const float aspect = Pool::AspectOf(Pool::kWindow);
    const float halfHeight = camera.NearPlane * std::tan(camera.FovYRadians * 0.5f);
    for (int pitch = -90; pitch <= 90; pitch += 5)
        for (int roll = -90; roll <= 90; roll += 5)
        {
            const Quatf turn = Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(static_cast<float>(pitch)))
                * Quatf::FromAxisAngle(Vec3d::Forward(), ToRadians(static_cast<float>(roll)));
            float highest = 0.0f;
            for (const float x : { -aspect * halfHeight, aspect * halfHeight })
                for (const float y : { -halfHeight, halfHeight })
                    highest = std::max(highest, std::abs(turn.RotateVector(Vec3d(x, y, -camera.NearPlane)).Y));
            const float reach = NearPlaneReach(camera, camera.FovYRadians, aspect, turn, Vec3d::Up());
            EXPECT_GT(reach, highest) << pitch << " " << roll;
            EXPECT_LT(reach, highest + 0.01f) << pitch << " " << roll;
        }
    EXPECT_LT(Pool::Clearance(), 0.08f) << "a level eye steps no further than it has to";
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
    for (const float height : { 0.02f, -0.02f, 0.1f, -0.02f })
        EXPECT_GT(pool.DrawnHeight(height), 0.0f) << height;
    (void)pool.DrawnHeight(-0.5f);
    for (const float height : { -0.02f, 0.02f, -0.1f, 0.02f })
        EXPECT_LT(pool.DrawnHeight(height), 0.0f) << height;
    EXPECT_GT(pool.DrawnHeight(0.05f), 0.0f) << "and comes out as soon as it is over the surface";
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
    const PresentedFrame frame = ResolvePresentedFrame(pool.Entities, pool.Camera, Pool::kWindow, {});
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

TEST(FluidView, GoingThroughASurfaceIsEasedBothWays)
{
    Views views;
    const auto at = [&](float height) { return views.DrawnFrom(Pool::At(Vec3d(0.0f, height, 0.0f))); };
    EXPECT_FALSE(views.Show(at(0.1f), 0.0).has_value());
    EXPECT_FALSE(views.Held(kFluidFilmEffectName).has_value());

    const float first = views.Show(at(-0.1f), 1.0)->Weight;
    EXPECT_GT(first, 0.0f);
    EXPECT_LT(first, 0.5f) << "it thickens";
    EXPECT_TRUE(views.Held(kFluidFilmEffectName).has_value());
    const float second = views.Show(at(-0.1f), 1.05)->Weight;
    EXPECT_GT(second, first);
    EXPECT_EQ(views.Show(at(-0.1f), 2.0)->Weight, 1.0f);
    EXPECT_FALSE(views.Held(kFluidFilmEffectName).has_value());

    EXPECT_FALSE(views.Show(at(0.1f), 3.0).has_value()) << "no fluid dims a dry room";
    const std::optional<PostEffectFrameEntry> wet = views.Held(kFluidFilmEffectName);
    ASSERT_TRUE(wet.has_value());
    EXPECT_EQ(wet->Params[0], 0.1f) << "it is the fluid it came out of";
    (void)views.Show(at(0.1f), 3.2);
    EXPECT_LT(views.Held(kFluidFilmEffectName)->Weight, wet->Weight);
    (void)views.Show(at(0.1f), 3.2);
    EXPECT_GT(views.Held(kFluidFilmEffectName)->Weight, 0.0f) << "a pause holds it";
    (void)views.Show(at(0.1f), 4.0);
    EXPECT_FALSE(views.Held(kFluidFilmEffectName).has_value());
}

TEST(FluidView, AnEyePutUnderOrTakenOutWentThroughNothing)
{
    Views views;
    EXPECT_EQ(views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, -1.0f, 0.0f))), 0.0)->Weight, 1.0f);
    EXPECT_FALSE(views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, 3.0f, 0.0f))), 0.1).has_value());
    EXPECT_FALSE(views.Held(kFluidFilmEffectName).has_value());
    EXPECT_EQ(views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, -1.0f, 0.0f))), 0.2)->Weight, 1.0f);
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
    (void)views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, 0.5f, 0.0f))), 0.1);
    EXPECT_EQ(views.Held(kFluidFilmEffectName)->Params[3], 0.0f);
}

TEST(FluidView, HoldsTheVolumesMixWhileTheEyeIsUnder)
{
    Views views;
    const PresentedFrame under = views.DrawnFrom(Pool::At(Vec3d(0.0f, -1.0f, 0.0f)));
    const PresentedFrame over = views.DrawnFrom(Pool::At(Vec3d(0.0f, 0.5f, 0.0f)));
    (void)views.Show(under);
    EXPECT_TRUE(views.HeldMixes().empty()) << "a volume that names none sounds dry";

    views.Water.Entities.TryGet<FluidVolume>(views.Water.Fluid)->SubmergedMix = kAnyMix;
    (void)views.Show(over);
    EXPECT_TRUE(views.HeldMixes().empty());
    (void)views.Show(under);
    (void)views.Show(under);
    EXPECT_EQ(views.HeldMixes(), std::vector{ kAnyMix });
    constexpr DataAssetHandle thicker{ .Index = 2, .Generation = 1 };
    views.Water.Entities.TryGet<FluidVolume>(views.Water.Fluid)->SubmergedMix = thicker;
    (void)views.Show(under);
    EXPECT_EQ(views.HeldMixes(), std::vector{ thicker }) << "one takes the other's place";
    (void)views.Show(PresentedFrame{});
    EXPECT_EQ(views.HeldMixes(), std::vector{ thicker }) << "a minimised window has not left the water";
    (void)views.Show(over);
    EXPECT_TRUE(views.HeldMixes().empty());
}

TEST(FluidView, AVolumeThatGoesTakesItsMixWithItEvenWithNoView)
{
    Views views;
    views.Water.Entities.TryGet<FluidVolume>(views.Water.Fluid)->SubmergedMix = kAnyMix;
    (void)views.Show(views.DrawnFrom(Pool::At(Vec3d(0.0f, -1.0f, 0.0f))));
    ASSERT_EQ(views.HeldMixes().size(), 1u);
    views.Water.Entities.DestroyEntity(views.Water.Fluid);
    SweepDataAssetHolders<MixState>(views.Water.Entities);
    EXPECT_TRUE(views.HeldMixes().empty());
}

TEST(FluidView, TheEditorOffersMixStatesForAVolumesMix)
{
    const auto& fields = RuntimeFieldsOf<FluidVolume>();
    const auto mix = std::ranges::find(fields, "submerged_mix", &RuntimeField::Name);
    ASSERT_NE(mix, fields.end());
    EXPECT_EQ(mix->DataSubtype, kMixStateType) << "physics writes the name out, as it knows nothing of audio";
}
