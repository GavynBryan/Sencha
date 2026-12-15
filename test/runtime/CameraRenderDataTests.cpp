#include <gtest/gtest.h>

#include <camera/CameraExclusion.h>
#include <camera/PresentedFrame.h>
#include <world/transform/TransformHistory.h>
#include <components/ActiveCameraService.h>
#include <components/CameraComponent.h>
#include <ecs/World.h>
#include <render/extract/Camera.h>
#include <world/transform/TransformComponents.h>

namespace
{
    // Enough of a world to build camera render data: an active camera with a
    // projection and a world transform, and a target for it to watch.
    struct CameraDataHarness
    {
        CameraDataHarness()
        {
            WorldState.RegisterComponent<CameraComponent>();
            WorldState.RegisterComponent<CameraExclusion>();
            WorldState.RegisterComponent<LocalTransform>();
            WorldState.RegisterComponent<WorldTransform>();
            WorldState.RegisterComponent<WorldTransformHistory>();

            Target = WorldState.CreateEntity();
            WorldState.AddComponent<WorldTransform>(Target, {});

            Camera = WorldState.CreateEntity();
            WorldState.AddComponent<CameraComponent>(Camera, {});
            WorldState.AddComponent<WorldTransform>(Camera, {});
            WorldState.AddResource<ActiveCameraService>().SetActive(Camera);
        }

        void Exclude(EntityId entity)
        {
            WorldState.AddComponent<CameraExclusion>(Camera, CameraExclusion{ entity });
        }

        [[nodiscard]] bool Build(CameraRenderData& out)
        {
            return CameraRenderDataSystem::Build(
                WorldState.GetResource<ActiveCameraService>(),
                WorldState,
                RenderExtent{ 1280, 720 },
                out);
        }

        World WorldState;
        EntityId Camera;
        EntityId Target;
    };
}

// The exclusion is derived per frame from the rig, so the render domain learns
// which entity to skip without any component carrying a per-viewer flag.
TEST(CameraRenderDataExclusion, AnExcludedEntityReachesTheFrame)
{
    CameraDataHarness harness;
    harness.Exclude(harness.Target);

    CameraRenderData data;
    ASSERT_TRUE(harness.Build(data));
    EXPECT_EQ(data.ExcludedEntity, harness.Target);
}

TEST(CameraRenderDataExclusion, AnEmptyExclusionExcludesNothing)
{
    CameraDataHarness harness;
    harness.Exclude(EntityId{});

    CameraRenderData data;
    ASSERT_TRUE(harness.Build(data));
    EXPECT_FALSE(data.ExcludedEntity.IsValid());
}

// Editor viewports and authored scene cameras have no rig. They must draw
// everything rather than inherit whatever the field last held.
TEST(CameraRenderDataExclusion, CameraWithoutAnExclusionExcludesNothing)
{
    CameraDataHarness harness;

    CameraRenderData data;
    data.ExcludedEntity = EntityId{ 3, 1 };
    ASSERT_TRUE(harness.Build(data));
    EXPECT_FALSE(data.ExcludedEntity.IsValid())
        << "a rigless camera must clear a stale exclusion, not keep it";
}

// Rigs are optional vocabulary. An editor viewport and a headless render world
// never register the component at all, and building camera data must not
// require them to start doing so.
TEST(CameraRenderDataExclusion, WorldWithoutTheExclusionComponentStillBuilds)
{
    World world;
    world.RegisterComponent<CameraComponent>();
    world.RegisterComponent<WorldTransform>();

    const EntityId camera = world.CreateEntity();
    world.AddComponent<CameraComponent>(camera, {});
    world.AddComponent<WorldTransform>(camera, {});
    world.AddResource<ActiveCameraService>().SetActive(camera);

    CameraRenderData data;
    ASSERT_TRUE(CameraRenderDataSystem::Build(
        world.GetResource<ActiveCameraService>(),
        world,
        RenderExtent{ 1280, 720 },
        data));
    EXPECT_FALSE(data.ExcludedEntity.IsValid());
}

// Switching to third person while running has to restore the body immediately;
// the field is rebuilt every frame rather than latched at spawn.
// The excluded entity died. Excluding whatever recycles its slot would hide a
// stranger from this camera; excluding nothing is the only honest answer.
TEST(CameraRenderDataExclusion, ADeadExcludedEntityExcludesNothing)
{
    CameraDataHarness harness;
    harness.Exclude(harness.Target);

    CameraRenderData data;
    ASSERT_TRUE(harness.Build(data));
    ASSERT_EQ(data.ExcludedEntity, harness.Target);

    harness.WorldState.DestroyEntity(harness.Target);
    ASSERT_TRUE(harness.Build(data));
    EXPECT_FALSE(data.ExcludedEntity.IsValid());
}

// The active camera itself died -- a game deactivated nothing and its level
// unloaded under it. Build declines and leaves the output alone, which is the
// no-camera path Blank runs for its whole life.
TEST(CameraRenderDataExclusion, ADeadActiveCameraBuildsNothing)
{
    CameraDataHarness harness;
    CameraRenderData data;
    ASSERT_TRUE(harness.Build(data));

    harness.WorldState.DestroyEntity(harness.Camera);
    data.ExcludedEntity = EntityId{ 3, 1 };
    EXPECT_FALSE(harness.Build(data));
    EXPECT_EQ(data.ExcludedEntity, (EntityId{ 3, 1 })) << "out must be untouched";
}

// A camera that carries pose history is drawn from the same blend every mesh
// is. A camera drawn from its tick pose while the world around it is drawn
// between ticks steps against that world every frame.
TEST(CameraRenderDataExclusion, ACameraWithHistoryIsDrawnFromTheBlend)
{
    CameraDataHarness harness;
    harness.WorldState.AddComponent<WorldTransformHistory>(harness.Camera, WorldTransformHistory{
        .Previous = Transform3f(Vec3d(0.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One()),
        .Current = Transform3f(Vec3d(10.0f, 0.0f, 0.0f), Quatf::Identity(), Vec3d::One()),
        .State = HistoryState::Steady });

    CameraRenderData data;
    ASSERT_TRUE(CameraRenderDataSystem::Build(
        harness.WorldState.GetResource<ActiveCameraService>(), harness.WorldState,
        RenderExtent{ 640, 480 }, data, 0.5));
    EXPECT_EQ(data.Position, Vec3d(5.0f, 0.0f, 0.0f));
}

// A first-person camera hides its body and whatever is drawn as part of it;
// a camera excluding nothing hides nothing, even what names no root.
TEST(CameraRenderDataExclusion, ExcludesItsEntityAndWhatIsPresentedWithItInTheImageTheEyeStandsIn)
{
    CameraRenderData camera;
    const EntityId body{ 3, 1 };
    const EntityId rifle{ 4, 1 };
    const EntityId other{ 5, 1 };
    const EntityImage carried = EntityImage::CarriedOutOf(LinkId{ 7 }, DockSide::B);
    for (const EntityImage image : { EntityImage::WhereItStands(), carried })
    {
        EXPECT_FALSE(camera.Excludes(rifle, EntityId{}, image));
        EXPECT_FALSE(camera.Excludes(rifle, body, image));
    }

    camera.ExcludedEntity = body;
    for (const EntityImage eye : { EntityImage::WhereItStands(), carried })
    {
        camera.ExcludedImage = eye;
        for (const EntityImage image : { EntityImage::WhereItStands(), carried })
        {
            EXPECT_EQ(camera.Excludes(body, EntityId{}, image), image == eye);
            EXPECT_EQ(camera.Excludes(rifle, body, image), image == eye);
            EXPECT_FALSE(camera.Excludes(rifle, other, image));
            EXPECT_FALSE(camera.Excludes(other, EntityId{}, image));
        }
    }
}

TEST(CameraRenderDataTime, TheViewCarriesThePresentedMoment)
{
    CameraDataHarness harness;
    const PresentedFrame frame = ResolvePresentedFrame(harness.WorldState, harness.Camera, RenderExtent{ 1280, 720 },
                                                       PresentationTime{ .SimulationSeconds = 2.5 });

    CameraRenderData data;
    ASSERT_TRUE(CameraRenderDataSystem::Build(frame, harness.WorldState, data));
    EXPECT_DOUBLE_EQ(data.TimeSeconds, 2.5);
}
