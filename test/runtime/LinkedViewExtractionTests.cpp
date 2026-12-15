#include "LinkedViewTestScene.h"
#include "ParticleTestContent.h"

#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <array>
#include <vector>

using namespace LinkedViewTestScene;

// Two links side by side in front of the eye, each into its own far zone: what
// RenderViewExtraction::ExtractLinkedViews writes into the records and the
// frame's state, through the real light and particle extraction.
namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };
constexpr StoragePartitionId kCellar{ 5 };

const CameraRenderData kEye = Eye(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);
const ApertureFrame kHallEnd = Aperture(Vec3d{ 40.0f, 1.5f, 0.0f }, 0.0f);
const ApertureFrame kCellarEnd = Aperture(Vec3d{ 80.0f, 1.5f, 0.0f }, 0.0f);

constexpr const char* kStill = R"({ "emitters": [ { "max_particles": 64, "bursts": [ { "count": 10 } ],
    "lifetime": [5, 5], "size": [0.2, 0.2] } ] })";

struct TwoLinks
{
    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets;
    World Entities;
    ParticleTestContent Particles;
    ParticleMeshSource NoMeshes{};
    std::vector<ResolvedLink> Links{
        Link(1, Aperture(Vec3d{ -1.5f, 1.5f, 0.0f }, 180.0f), kHallEnd, kRoom, kHall),
        Link(2, Aperture(Vec3d{ 1.5f, 1.5f, 0.0f }, 180.0f), kCellarEnd, kRoom, kCellar),
    };
    std::array<RenderViewFrame, kMaxRenderViews> Views;
    LinkedViewFrame State;
    RenderViewExtraction Extraction;

    TwoLinks()
    {
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Entities.RegisterComponent<PointLightComponent>();
        Entities.RegisterComponent<SpotLightComponent>();
        // A light four metres out from each far end, one in the near room, and a
        // persistent one by the hall's far end.
        Light(kHall, kHallEnd.Origin + kHallEnd.Normal * 4.0f, 1.0f);
        Light(kCellar, kCellarEnd.Origin + kCellarEnd.Normal * 4.0f, 2.0f);
        Light(kRoom, Vec3d{ 0.0f, 1.5f, -2.0f }, 3.0f);
        Light(PersistentStoragePartition, kHallEnd.Origin + kHallEnd.Normal * 3.0f, 4.0f);

        const DataAssetHandle still = Particles.Add("asset://fx/still.sdata", kStill);
        (void)Particles.Emit(still, kHallEnd.Origin + kHallEnd.Normal * 5.0f);
        (void)Particles.Emit(still, kCellarEnd.Origin + kCellarEnd.Normal * 5.0f);

        RenderViewFrame& main = Views[kMainRenderView];
        main.Camera = kEye;
        main.DirectionProjection = kEye.Projection;
        main.Lights.DiffuseWrap = 0.6f;
    }

    void Light(StoragePartitionId partition, const Vec3d& at, float intensity)
    {
        const EntityId entity = Entities.CreateEntity(partition);
        WorldTransform transform{};
        transform.Value.Position = at;
        Entities.AddComponent(entity, transform);
        PointLightComponent light{};
        light.Intensity = intensity;
        light.Range = 10.0f;
        Entities.AddComponent(entity, light);
    }

    std::size_t Extract(std::uint32_t maxViews, ParticleBudgets budget)
    {
        return Extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{
                .Entities = Entities,
                .Active = Links,
                .Caches = RenderExtractCaches{ Meshes, Materials, MaterialSets },
                .Extent = RenderExtent{ 1280, 720 },
                .Settings = LinkedViewSettings{ .MaxViews = maxViews },
                .Particles = &Particles.Runtime,
                .ParticleBudget = budget,
                .ParticleMeshes = &NoMeshes,
            },
            Views, State, nullptr);
    }
};

float XOf(const GpuLight& light)
{
    return light.PositionRange.X;
}
} // namespace

TEST(LinkedViewExtraction, EachChosenViewFillsTheNextRecordFromItsOwnZone)
{
    TwoLinks scene;
    const std::size_t active = scene.Extract(2, ParticleBudgets{ 1000, 1000 });
    ASSERT_EQ(active, 3u);
    ASSERT_EQ(scene.State.Views().size(), 2u);
    // Equal on screen, so link order: the hall's view is record 1, the cellar's record 2.
    EXPECT_EQ(scene.State.Views()[0].Key.Link, LinkId{ 1 });
    EXPECT_EQ(scene.State.Views()[0].Record, 1u);
    EXPECT_EQ(scene.State.Views()[1].Record, 2u);
    EXPECT_FALSE(scene.State.Views()[0].Scissor.IsEmpty());

    const StoragePartitionSet& hallSeen = scene.Extraction.PartitionsOf(0);
    EXPECT_TRUE(hallSeen.Contains(kHall));
    EXPECT_TRUE(hallSeen.Contains(PersistentStoragePartition));
    EXPECT_FALSE(hallSeen.Contains(kRoom));
    EXPECT_FALSE(hallSeen.Contains(kCellar));
    EXPECT_TRUE(scene.Extraction.PartitionsOf(1).Contains(kCellar));

    const RenderViewFrame& hall = scene.Views[1];
    const RenderViewFrame& cellar = scene.Views[2];
    ASSERT_EQ(hall.Lights.Count, 2u) << "the hall's light and the persistent one beside it";
    ASSERT_EQ(cellar.Lights.Count, 1u);
    EXPECT_NEAR(XOf(cellar.Lights.Lights[0]), kCellarEnd.Origin.X, 1.0e-3f);
    EXPECT_FLOAT_EQ(hall.Lights.DiffuseWrap, 0.6f) << "the main view's tunables";
    EXPECT_EQ(hall.DirectionProjection, kEye.Projection);
    EXPECT_EQ(hall.Particles.Instances.size(), 10u);
    EXPECT_EQ(cellar.Particles.Instances.size(), 10u);
    EXPECT_TRUE(scene.Views[kMainRenderView].FlatApertures.empty());
}

TEST(LinkedViewExtraction, OnlyTheMainViewClampsItsSurfacesToTheNearestDepth)
{
    TwoLinks scene;
    ASSERT_EQ(scene.Extract(2, ParticleBudgets{ 1000, 1000 }), 3u);
    EXPECT_TRUE(scene.Views[kMainRenderView].ClampsSurfaceDepth);
    EXPECT_FALSE(scene.Views[1].ClampsSurfaceDepth);
    EXPECT_FALSE(scene.Views[2].ClampsSurfaceDepth);
}

TEST(LinkedViewExtraction, AViewHidesWhatTheEyeHidesInTheImageItLooksOutOf)
{
    TwoLinks scene;
    const EntityId body = scene.Entities.CreateEntity(kHall);
    CameraRenderData& eye = scene.Views[kMainRenderView].Camera;
    eye.ExcludedEntity = body;
    ASSERT_EQ(scene.Extract(2, ParticleBudgets{ 1000, 1000 }), 3u);
    EXPECT_TRUE(scene.Views[1].Camera.Excludes(body, {}, EntityImage::CarriedOutOf(LinkId{ 1 }, DockSide::B)));
    EXPECT_TRUE(scene.Views[2].Camera.Excludes(body, {}, EntityImage::CarriedOutOf(LinkId{ 2 }, DockSide::B)));
    EXPECT_FALSE(scene.Views[1].Camera.Excludes(body, {}, EntityImage::WhereItStands())) << "the eye sees whoever stands there";
    EXPECT_FALSE(scene.Views[2].Camera.Excludes(body, {}, EntityImage::WhereItStands()));

    // The eye's offset carried it out of the first link's room end, away from its body in the hall.
    eye.ExcludedImage = EntityImage::CarriedOutOf(LinkId{ 1 }, DockSide::A);
    ASSERT_EQ(scene.Extract(2, ParticleBudgets{ 1000, 1000 }), 3u);
    ASSERT_EQ(scene.State.Views()[0].Key, (LinkedViewKey{ LinkId{ 1 }, DockSide::A }));
    EXPECT_TRUE(scene.Views[1].Camera.Excludes(body, {}, EntityImage::WhereItStands()))
        << "its camera stands inside the body the eye hides";
    EXPECT_EQ(scene.Views[2].Camera.ExcludedImage, EntityImage::None()) << "another link still shows the body";
}

TEST(LinkedViewExtraction, TheParticleBudgetIsHandedOnFromTheMainViewInOrder)
{
    TwoLinks scene;
    scene.Views[kMainRenderView].Particles.Instances.resize(20);
    (void)scene.Extract(2, ParticleBudgets{ 30, 1000 });
    EXPECT_EQ(scene.Views[1].Particles.Instances.size(), 10u) << "the ten the main view left";
    EXPECT_EQ(scene.Views[1].Particles.ParticlesOverBudget, 0u);
    EXPECT_TRUE(scene.Views[2].Particles.Instances.empty());
    EXPECT_EQ(scene.Views[2].Particles.ParticlesOverBudget, 10u);
}

TEST(LinkedViewExtraction, PastTheCapTheNearEndIsDrawnFlatInTheMainView)
{
    TwoLinks scene;
    EXPECT_EQ(scene.Extract(1, ParticleBudgets{ 1000, 1000 }), 2u);
    EXPECT_EQ(scene.State.OverCapCount(), 1u);
    ASSERT_EQ(scene.Views[kMainRenderView].FlatApertures.size(), 1u);
    EXPECT_EQ(scene.Views[kMainRenderView].FlatApertures[0], scene.Links[1].FrameA);
    EXPECT_EQ(scene.State.DroppedCount(), 1u + 1u) << "the one past the cap, and the chosen one not drawn yet";
}
