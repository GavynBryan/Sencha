#include "CapturedLog.h"
#include "LinkedViewTestScene.h"
#include "ParticleTestContent.h"

#include <core/logging/LoggingProvider.h>
#include <jobs/JobSystem.h>
#include <ecs/World.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PointLightComponent.h>
#include <render/SpotLightComponent.h>
#include <render/StaticMeshComponent.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/outline/OutlineFrame.h>
#include <render/skinned_mesh/SkinnedMeshComponent.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <array>
#include <cstring>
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

// A wall the near ends lie flat on: its face is the plane z 0 they face out of.
RenderQueueItem NearWall(float left, float right)
{
    RenderQueueItem wall{};
    wall.Mesh = StaticMeshHandle{ 1, 1 };
    wall.Material = MaterialHandle{ 1, 1 };
    wall.WorldBounds = Aabb3d(Vec3d{ left, 0.0f, -0.3f }, Vec3d{ right, 4.0f, 0.0f });
    return wall;
}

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
    RenderViewRecords Views;
    LinkedViewFrame State;
    OutlineFrame Outlines;
    CapturedLog& Logged = Logging.AddSink<CapturedLog>();
    RenderViewExtraction Extraction{ &Logging.GetLogger<RenderViewExtraction>() };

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

        RenderViewFrame& main = Views.Main();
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
        Extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{
                .Entities = Entities,
                .Active = Links,
                .Caches = RenderExtractCaches{ Meshes, Materials, MaterialSets },
                .Extent = RenderExtent{ 1280, 720 },
                .Settings = LinkedViewSettings{ .MaxViews = maxViews },
                .Particles = &Particles.Runtime,
                .ParticleBudget = budget,
                .ParticleMeshes = &NoMeshes,
                .Outlines = &Outlines,
            },
            Views, State, nullptr);
        return Views.Count();
    }

    // One frame of the main view looking at `wall`.
    void ExtractLookingAt(const RenderQueueItem& wall, std::uint32_t maxViews)
    {
        RenderViewFrame& main = Views.Main();
        main.Queue.Reset();
        main.FlatApertures.clear();
        main.Queue.AddOpaque(wall);
        (void)Extract(maxViews, ParticleBudgets{ 1000, 1000 });
    }
};

// A link whose two ends face each other four metres apart in one room, the eye two
// metres in front of the near one: a corridor of views, each a link deeper. Particles
// hang behind the eye, where only the views see them.
struct Corridor
{
    LoggingProvider Logging;
    StaticMeshCache Meshes{ Logging, GpuBuffers{} };
    MaterialCache Materials;
    MaterialSetCache MaterialSets{ &Materials };
    World Entities;
    ParticleTestContent Particles;
    ParticleMeshSource NoMeshes{};
    std::vector<ResolvedLink> Links{
        Link(1, Aperture(Vec3d{ 0.0f, 1.5f, 0.0f }, 180.0f), Aperture(Vec3d{ 0.0f, 1.5f, 4.0f }, 0.0f), kRoom, kRoom),
    };
    RenderViewRecords Views;
    LinkedViewFrame State;
    RenderViewExtraction Extraction;

    Corridor()
    {
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Entities.RegisterComponent<PointLightComponent>();
        Entities.RegisterComponent<SpotLightComponent>();
        const DataAssetHandle still = Particles.Add("asset://fx/still.sdata", kStill);
        (void)Particles.Emit(still, Vec3d{ 0.2f, 1.4f, 3.0f });

        RenderViewFrame& main = Views.Main();
        main.Camera = Eye(Vec3d{ 0.0f, 1.5f, 2.0f }, 0.0f);
        main.DirectionProjection = main.Camera.Projection;
    }

    // A wall in the room itself, its face in the near end's plane.
    void WithAWallBehindTheNearEnd()
    {
        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d(Vec3d{ -4.0f, 0.0f, -0.3f }, Vec3d{ 4.0f, 4.0f, 0.0f });
        mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
        const std::array<MaterialHandle, 1> slots{ Materials.Create(Material{}) };
        const EntityId wall = Entities.CreateEntity(kRoom);
        Entities.AddComponent(wall, WorldTransform{});
        Entities.AddComponent(wall, StaticMeshComponent{ .Mesh = Meshes.Adopt("wall", mesh),
                                                         .Materials = MaterialSets.Acquire(slots) });
    }

    void WithABodyTurningUpright()
    {
        GpuStaticMesh mesh;
        mesh.LocalBounds = Aabb3d(Vec3d{ -0.3f, -0.9f, -0.3f }, Vec3d{ 0.3f, 0.9f, 0.3f });
        mesh.Sections.push_back({ .IndexOffset = 0, .IndexCount = 3, .MaterialSlot = 0 });
        const std::array<MaterialHandle, 1> slots{ Materials.Create(Material{}) };
        WorldTransformHistory history;
        history.Previous.Position = Vec3d{ 0.3f, 1.4f, 1.5f };
        history.Current.Position = Vec3d{ 0.4f, 1.4f, 1.3f };
        history.State = HistoryState::Steady;
        history.Stance = DrawnStance::Righting;
        history.Lean = { .Offset = Vec3d{ 0.0f, -0.2f, 0.1f }, .Turn = Quatf::FromPitchYawRoll(0.4f, 0.2f, 0.9f) };
        const EntityId body = Entities.CreateEntity(kRoom);
        Entities.AddComponent(body, WorldTransform{ history.Current });
        Entities.AddComponent(body, history);
        Entities.AddComponent(body, StaticMeshComponent{ .Mesh = Meshes.Adopt("body", mesh),
                                                         .Materials = MaterialSets.Acquire(slots) });
    }

    std::size_t Extract(LinkedViewSettings settings, JobSystem* jobs = nullptr,
                        RenderExtent extent = RenderExtent{ 1280, 720 })
    {
        Views.Main().FlatApertures.clear();
        Extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{
                .Entities = Entities,
                .Active = Links,
                .Caches = RenderExtractCaches{ Meshes, Materials, MaterialSets },
                .Extent = extent,
                .Settings = settings,
                .Particles = &Particles.Runtime,
                .ParticleBudget = ParticleBudgets{ 1000, 1000 },
                .ParticleMeshes = &NoMeshes,
                .Jobs = jobs,
            },
            Views, State, nullptr);
        return Views.Count();
    }
};

bool Within(const PixelRect& inner, const PixelRect& outer)
{
    return inner.X >= outer.X && inner.Y >= outer.Y
        && inner.X + static_cast<std::int32_t>(inner.Width) <= outer.X + static_cast<std::int32_t>(outer.Width)
        && inner.Y + static_cast<std::int32_t>(inner.Height) <= outer.Y + static_cast<std::int32_t>(outer.Height);
}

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
    EXPECT_TRUE(scene.Views.Main().FlatApertures.empty());
}

TEST(LinkedViewExtraction, OnlyTheMainViewClampsItsSurfacesToTheNearestDepth)
{
    TwoLinks scene;
    ASSERT_EQ(scene.Extract(2, ParticleBudgets{ 1000, 1000 }), 3u);
    EXPECT_TRUE(scene.Views.Main().ClampsSurfaceDepth);
    EXPECT_FALSE(scene.Views[1].ClampsSurfaceDepth);
    EXPECT_FALSE(scene.Views[2].ClampsSurfaceDepth);
}

TEST(LinkedViewExtraction, AViewHidesWhatTheEyeHidesInTheImageItLooksOutOf)
{
    TwoLinks scene;
    const EntityId body = scene.Entities.CreateEntity(kHall);
    CameraRenderData& eye = scene.Views.Main().Camera;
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
    scene.Views.Main().Particles.Instances.resize(20);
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
    ASSERT_EQ(scene.Views.Main().FlatApertures.size(), 1u);
    EXPECT_EQ(scene.Views.Main().FlatApertures[0], scene.Links[1].FrameA);
    EXPECT_EQ(scene.State.DroppedCount(), 1u + 1u) << "the one past the cap, and the chosen one not drawn yet";
}

TEST(LinkedViewExtraction, ANestedViewFillsARecordAfterTheViewItIsShownIn)
{
    Corridor corridor;
    ASSERT_EQ(corridor.Extract(LinkedViewSettings{ .MaxViews = 4, .MaxDepth = 4 }), 5u);
    const std::span<const LinkedView> views = corridor.State.Views();
    ASSERT_EQ(views.size(), 4u);
    for (std::size_t slot = 0; slot < views.size(); ++slot)
    {
        EXPECT_EQ(views[slot].Record, slot + 1);
        EXPECT_EQ(views[slot].Parent, slot) << "each level shows in the one before; the first in the main view";
        EXPECT_FALSE(views[slot].Scissor.IsEmpty());
        if (slot > 0)
        {
            EXPECT_TRUE(Within(views[slot].Scissor, views[slot - 1].Scissor));
            EXPECT_LT(views[slot].Scissor.Width, views[slot - 1].Scissor.Width);
        }
        EXPECT_EQ(views[slot].Scissor, ScissorForBounds(views[slot].Screen, corridor.State.TargetExtent()))
            << "every depth draws into one target extent, the screen's own";
        // Its cull frustum is moved in to the scissor.
        const RenderViewFrame& record = corridor.Views[views[slot].Record];
        const Frustum full = Frustum::FromViewProjection(record.Camera.ViewProjection);
        EXPECT_FALSE(record.Camera.ViewFrustum.Planes[Frustum::Left] == full.Planes[Frustum::Left]);
        EXPECT_EQ(record.Particles.Instances.size(), 10u) << "the particles behind the eye, through every level";
    }
    EXPECT_TRUE(corridor.Views.Main().FlatApertures.empty());
    for (std::size_t record = 1; record < 4; ++record)
        EXPECT_TRUE(corridor.Views[record].FlatApertures.empty()) << record;
    ASSERT_EQ(corridor.Views[4].FlatApertures.size(), 1u) << "the fifth level, past the depth";
    EXPECT_EQ(corridor.Views[4].FlatApertures[0], corridor.Links[0].FrameA);
    EXPECT_EQ(corridor.State.RequestCounts().DepthLimited, 1u);
    EXPECT_EQ(corridor.State.OverCapCount(), 0u);
    EXPECT_TRUE(corridor.Views.Main().ClampsSurfaceDepth);
    EXPECT_FALSE(corridor.Views[2].ClampsSurfaceDepth);
}

TEST(LinkedViewExtraction, PastTheBudgetTheDeepestLevelIsDrawnFlatInTheViewItIsSeenIn)
{
    Corridor corridor;
    ASSERT_EQ(corridor.Extract(LinkedViewSettings{ .MaxViews = 2, .MaxDepth = 8 }), 3u);
    EXPECT_EQ(corridor.State.OverCapCount(), 1u);
    EXPECT_TRUE(corridor.Views[1].FlatApertures.empty());
    ASSERT_EQ(corridor.Views[2].FlatApertures.size(), 1u);
    EXPECT_EQ(corridor.Views[2].FlatApertures[0], corridor.Links[0].FrameA);

    // One link deep, the first view draws the second level flat and nothing else is drawn.
    ASSERT_EQ(corridor.Extract(LinkedViewSettings{ .MaxViews = 4, .MaxDepth = 1 }), 2u);
    EXPECT_EQ(corridor.State.OverCapCount(), 0u);
    ASSERT_EQ(corridor.Views[1].FlatApertures.size(), 1u);
    EXPECT_EQ(corridor.State.RequestCounts().DepthLimited, 1u);
}

// Every request selection makes becomes a view or is counted past the cap, whatever the
// budget or the target the frame has: none is lost uncounted.
TEST(LinkedViewExtraction, EveryRequestIsAViewOrCountedPastTheCap)
{
    Corridor corridor;
    const LinkedViewSettings settings{ .MaxViews = 4, .MaxDepth = 4 };
    ASSERT_EQ(corridor.Extract(LinkedViewSettings{ .MaxViews = 1, .MaxDepth = 4 }), 2u) << "the main record and one more";
    ASSERT_EQ(corridor.State.Views().size(), 1u);
    EXPECT_EQ(corridor.State.RequestCount(), corridor.State.Views().size() + corridor.State.OverCapCount());
    EXPECT_EQ(corridor.State.OverCapCount(), 1u) << "the second level, past the one view allowed";
    ASSERT_EQ(corridor.Views[1].FlatApertures.size(), 1u);
    EXPECT_EQ(corridor.Views[1].FlatApertures[0], corridor.Links[0].FrameA);

    // With no target to draw into, every request is counted and drawn flat where it is seen.
    ASSERT_EQ(corridor.Extract(settings, nullptr, RenderExtent{}), 1u);
    EXPECT_TRUE(corridor.State.Views().empty());
    EXPECT_EQ(corridor.State.RequestCount(), 1u);
    EXPECT_EQ(corridor.State.OverCapCount(), 1u);
    EXPECT_EQ(corridor.Views.Main().FlatApertures.size(), 1u);

    // With the whole budget, the same frame draws its four levels and drops none.
    ASSERT_EQ(corridor.Extract(settings), 5u);
    EXPECT_EQ(corridor.State.RequestCount(), corridor.State.Views().size() + corridor.State.OverCapCount());
    EXPECT_EQ(corridor.State.OverCapCount(), 0u);
}

TEST(LinkedViewExtraction, ANestedViewHidesNoImageOfTheEyesBody)
{
    Corridor corridor;
    const EntityId body = corridor.Entities.CreateEntity(kRoom);
    corridor.Views.Main().Camera.ExcludedEntity = body;
    ASSERT_EQ(corridor.Extract(LinkedViewSettings{ .MaxViews = 3, .MaxDepth = 3 }), 4u);
    EXPECT_EQ(corridor.Views[1].Camera.ExcludedImage, EntityImage::CarriedOutOf(LinkId{ 1 }, DockSide::B));
    EXPECT_EQ(corridor.Views[2].Camera.ExcludedImage, EntityImage::None()) << "two links from the body";
    EXPECT_EQ(corridor.Views[3].Camera.ExcludedImage, EntityImage::None());
    for (std::size_t record = 1; record < 4; ++record)
        EXPECT_EQ(corridor.Views[record].Camera.ExcludedEntity, body);
}

TEST(LinkedViewExtraction, NestedViewsExtractTheSameOnWorkersAsInSeries)
{
    Corridor serial;
    Corridor parallel;
    JobSystem jobs(3);
    const LinkedViewSettings settings{ .MaxViews = 6, .MaxDepth = 6 };
    ASSERT_EQ(serial.Extract(settings), 7u);
    ASSERT_EQ(parallel.Extract(settings, &jobs), 7u);
    for (std::size_t record = 1; record < 7; ++record)
    {
        const ParticleRenderFrame& a = serial.Views[record].Particles;
        const ParticleRenderFrame& b = parallel.Views[record].Particles;
        ASSERT_EQ(a.Instances.size(), b.Instances.size()) << record;
        EXPECT_EQ(std::memcmp(a.Instances.data(), b.Instances.data(), a.Instances.size() * sizeof(ParticleRenderInstance)),
                  0)
            << record;
        EXPECT_EQ(serial.State.Views()[record - 1].Scissor, parallel.State.Views()[record - 1].Scissor);
        EXPECT_EQ(serial.State.Views()[record - 1].Path, parallel.State.Views()[record - 1].Path);
    }
}

TEST(LinkedViewExtraction, ABodyTurningUprightIsExtractedTheSameOnWorkersAsInSeries)
{
    Corridor serial;
    Corridor parallel;
    const LinkedViewSettings settings{ .MaxViews = 4, .MaxDepth = 4 };
    for (Corridor* corridor : { &serial, &parallel })
        corridor->WithABodyTurningUpright();
    JobSystem inSeries(0);
    JobSystem workers(3);
    const std::size_t views = serial.Extract(settings, &inSeries);
    ASSERT_EQ(parallel.Extract(settings, &workers), views);
    std::size_t drawn = 0;
    for (std::size_t record = 1; record < views; ++record)
    {
        const auto& a = serial.Views[record].Queue.Opaque();
        const auto& b = parallel.Views[record].Queue.Opaque();
        ASSERT_EQ(a.size(), b.size()) << record;
        for (std::size_t item = 0; item < a.size(); ++item, ++drawn)
            EXPECT_EQ(std::memcmp(&a[item].WorldMatrix, &b[item].WorldMatrix, sizeof(Mat4)), 0) << record;
    }
    EXPECT_GT(drawn, 0u);
}

// The wall is cut at exactly the openings whose surface the view draws: never a hole without a
// surface over it, whichever views the frame had room for.
TEST(LinkedViewExtraction, TheWallIsCutAtEveryOpeningTheViewDrawsASurfaceFor)
{
    for (const std::uint32_t maxViews : { 2u, 1u, 0u })
    {
        SCOPED_TRACE(maxViews);
        TwoLinks scene;
        scene.ExtractLookingAt(NearWall(-8.0f, 8.0f), maxViews);
        const RenderViewFrame& main = scene.Views.Main();
        EXPECT_EQ(scene.State.Views().size(), maxViews);
        EXPECT_EQ(main.Queue.OpeningCuts().size(), 2u);
        EXPECT_EQ(main.Queue.Opaque()[0].OpeningCutMask, 0b11u);
        EXPECT_EQ(scene.State.SurfaceCountIn(kMainRenderView, main), 2u);
        EXPECT_EQ(scene.Extraction.OpeningsClosed(), 0u);
    }
}

TEST(LinkedViewExtraction, AWallIsWholeAgainTheFrameItsLinkGoesInactive)
{
    TwoLinks scene;
    scene.ExtractLookingAt(NearWall(-8.0f, 8.0f), 2);
    ASSERT_EQ(scene.Views.Main().Queue.OpeningCuts().size(), 2u);
    scene.Links.pop_back();
    scene.ExtractLookingAt(NearWall(-8.0f, 8.0f), 2);
    EXPECT_EQ(scene.Views.Main().Queue.OpeningCuts().size(), 1u);
    EXPECT_EQ(scene.State.SurfaceCountIn(kMainRenderView, scene.Views.Main()), 1u);
    scene.Links.clear();
    scene.ExtractLookingAt(NearWall(-8.0f, 8.0f), 2);
    EXPECT_FALSE(scene.Views.Main().Queue.HasItemsDrawnInPart());
    EXPECT_EQ(scene.State.SurfaceCountIn(kMainRenderView, scene.Views.Main()), 0u);
}

TEST(LinkedViewExtraction, AnOutlinedWallIsCutWhereTheWallIs)
{
    TwoLinks scene;
    scene.Outlines.Queues[1].AddOpaque(NearWall(-8.0f, 0.0f));
    scene.Outlines.DrawOrder.push_back(OutlineStyleId{ 1 });
    scene.ExtractLookingAt(NearWall(-8.0f, 0.0f), 1);
    EXPECT_EQ(scene.Outlines.Queues[1].OpeningCuts().size(), 1u);
    EXPECT_EQ(scene.Outlines.Queues[1].Opaque()[0].OpeningCutMask, 1u);
}

// Past what a view can cut, an opening is closed: neither hole nor surface, so its wall is whole.
TEST(LinkedViewExtraction, OpeningsPastTheCutsOfAViewAreClosedCountedAndLoggedOnceAtEachEnd)
{
    const auto openings = [](std::uint32_t count) {
        std::vector<ResolvedLink> links;
        for (std::uint32_t index = 0; index < count; ++index)
            links.push_back(Link(index + 1,
                                 Aperture(Vec3d{ 0.4f * static_cast<float>(index) - 3.6f, 1.5f, 0.0f }, 180.0f,
                                          Vec2d{ 0.15f, 0.5f }),
                                 kHallEnd, kRoom, kHall));
        return links;
    };
    TwoLinks scene;
    const RenderViewFrame& main = scene.Views.Main();
    const RenderQueueItem wall = NearWall(-8.0f, 8.0f);

    scene.Links = openings(kMaxOpeningCuts);
    scene.ExtractLookingAt(wall, 2);
    EXPECT_EQ(main.Queue.OpeningCuts().size(), kMaxOpeningCuts);
    EXPECT_EQ(scene.State.SurfaceCountIn(kMainRenderView, main), kMaxOpeningCuts);
    EXPECT_EQ(scene.Extraction.OpeningsClosed(), 0u);
    EXPECT_EQ(scene.Logged.Count("Openings"), 0u);

    scene.Links = openings(kMaxOpeningCuts + 2);
    for (int frame = 0; frame < 3; ++frame)
    {
        scene.ExtractLookingAt(wall, 2);
        EXPECT_EQ(main.Queue.OpeningCuts().size(), kMaxOpeningCuts);
        EXPECT_EQ(scene.State.SurfaceCountIn(kMainRenderView, main), kMaxOpeningCuts);
        EXPECT_EQ(scene.Extraction.OpeningsClosed(), 2u);
    }
    EXPECT_EQ(scene.Logged.Count("Openings left closed"), 1u);

    scene.Links.clear();
    for (int frame = 0; frame < 2; ++frame)
        scene.ExtractLookingAt(wall, 2);
    EXPECT_EQ(scene.Extraction.OpeningsClosed(), 0u);
    EXPECT_EQ(scene.Logged.Count("Openings are all cut again"), 1u);
}

TEST(LinkedViewExtraction, EveryDepthCutsItsOwnWallAtTheOpeningsItShows)
{
    Corridor corridor;
    corridor.WithAWallBehindTheNearEnd();
    ASSERT_EQ(corridor.Extract(LinkedViewSettings{ .MaxViews = 2, .MaxDepth = 8 }), 3u);
    for (std::size_t record = 1; record < 3; ++record)
    {
        SCOPED_TRACE(record);
        const RenderViewFrame& view = corridor.Views[record];
        ASSERT_EQ(view.Queue.Opaque().size(), 1u);
        EXPECT_EQ(view.Queue.Opaque()[0].OpeningCutMask, 1u);
        EXPECT_EQ(corridor.State.SurfaceCountIn(record, view), 1u);
    }
}
