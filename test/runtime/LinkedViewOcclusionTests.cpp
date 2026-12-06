#include "LinkedViewTestScene.h"

#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <jobs/JobSystem.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/components/RigidBody.h>
#include <render/ApertureOcclusion.h>
#include <render/LinkedViewSelection.h>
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

// Apertures far down -Z from an eye at z = 6, small enough on screen to be proven
// hidden, behind walls of static collision standing in for the level's.
namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };
constexpr StoragePartitionId kUnseen{ 6 };
constexpr RenderExtent kExtent{ 1280, 720 };

const CameraRenderData kEye = Eye(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);
// Larger on screen, the nearer is ranked first while nothing is known to hide it.
const ApertureFrame kNearer = Aperture(Vec3d{ -5.0f, 1.5f, -50.0f }, 180.0f);
const ApertureFrame kFarther = Aperture(Vec3d{ 5.0f, 1.5f, -80.0f }, 180.0f);

ApertureFrame Elsewhere(float x)
{
    return Aperture(Vec3d{ x, 1.5f, -300.0f }, 0.0f);
}

std::vector<LinkedViewKey> KeysOf(std::span<const LinkedViewRequest> requests)
{
    std::vector<LinkedViewKey> keys;
    for (const LinkedViewRequest& request : requests)
        keys.push_back(request.Key);
    return keys;
}

const LinkedViewKey kNearerKey{ LinkId{ 1 }, DockSide::A };
const LinkedViewKey kFartherKey{ LinkId{ 2 }, DockSide::A };

struct WalledApertures
{
    World Entities;
    PhysicsWorld Physics;
    StoragePartitionSet Visible;
    RenderQueue Seen;
    std::vector<ResolvedLink> Links{
        Link(1, kNearer, Elsewhere(-40.0f), kRoom, kHall),
        Link(2, kFarther, Elsewhere(40.0f), kRoom, kHall),
    };

    WalledApertures()
    {
        Entities.RegisterComponent<RigidBody>();
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<StaticMeshComponent>();
        Entities.RegisterComponent<SkinnedMeshComponent>();
        Entities.RegisterComponent<PointLightComponent>();
        Entities.RegisterComponent<SpotLightComponent>();
        Visible.Add(PersistentStoragePartition);
        Visible.Add(kRoom);
        Visible.Add(kHall);
    }

    // A box of level collision: a static body owned by an entity with nothing else.
    EntityId Wall(const Vec3d& centre, const Vec3d& half, StoragePartitionId partition = kRoom,
                  BodyMotion motion = BodyMotion::Static)
    {
        const EntityId entity = Entities.CreateEntity(partition);
        if (motion != BodyMotion::Static)
            Entities.AddComponent(entity, RigidBody{ .Motion = motion });
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox(half);
        body.Position = centre;
        body.Motion = motion;
        body.Layer = motion == BodyMotion::Static ? CollisionLayer::Static : CollisionLayer::Moving;
        body.UserData = PackEntity(entity);
        (void)Physics.AddBody(body);
        return entity;
    }

    // A wall two metres in front of the nearer aperture, wider and taller than it.
    void HideTheNearer() { (void)Wall(Vec3d{ -5.0f, 1.5f, -48.0f }, Vec3d{ 3.0f, 3.0f, 0.25f }); }

    ApertureOcclusionInputs Occlusion(const PhysicsQueries& queries) const
    {
        return ApertureOcclusionInputs{
            .Physics = &queries, .Entities = &Entities, .Visible = &Visible, .Seen = &Seen, .Extent = kExtent };
    }

    LinkedViewSelection Select(std::uint32_t maxViews)
    {
        const PhysicsQueries queries(Physics);
        LinkedViewSelection selection;
        selection.Select(Links, {}, kEye, LinkedViewSettings{ .MaxViews = maxViews }, {}, Occlusion(queries));
        return selection;
    }
};

const LinkedViewRequest* Find(std::span<const LinkedViewRequest> requests, const LinkedViewKey& key)
{
    for (const LinkedViewRequest& request : requests)
        if (request.Key == key)
            return &request;
    return nullptr;
}
} // namespace

TEST(LinkedViewOcclusion, WithNothingInTheWayTheNearerApertureRanksFirst)
{
    WalledApertures scene;
    const LinkedViewSelection selection = scene.Select(1);
    ASSERT_EQ(selection.Requests().size(), 2u);
    EXPECT_EQ(KeysOf(selection.Chosen()), (std::vector<LinkedViewKey>{ kNearerKey }));
    for (const LinkedViewRequest& request : selection.Requests())
        EXPECT_FALSE(request.Hidden);
}

TEST(LinkedViewOcclusion, AHiddenApertureRanksAfterAVisibleOneUnderTheCap)
{
    WalledApertures scene;
    scene.HideTheNearer();
    const LinkedViewSelection selection = scene.Select(1);
    ASSERT_EQ(selection.Requests().size(), 2u) << "a hidden aperture still asks for a view";
    EXPECT_EQ(KeysOf(selection.Chosen()), (std::vector<LinkedViewKey>{ kFartherKey }));
    EXPECT_EQ(KeysOf(selection.OverCap()), (std::vector<LinkedViewKey>{ kNearerKey }));
    EXPECT_TRUE(selection.OverCap()[0].Hidden);
}

TEST(LinkedViewOcclusion, WithinTheCapNothingIsTestedAndAHiddenApertureStillDraws)
{
    WalledApertures scene;
    scene.HideTheNearer();
    const LinkedViewSelection selection = scene.Select(2);
    EXPECT_EQ(KeysOf(selection.Chosen()), (std::vector<LinkedViewKey>{ kNearerKey, kFartherKey }));
    for (const LinkedViewRequest& request : selection.Requests())
        EXPECT_FALSE(request.Hidden);
}

TEST(LinkedViewOcclusion, APartlyVisibleApertureCountsAsVisible)
{
    WalledApertures scene;
    // Covers the nearer aperture's left seven tenths; the aperture spans x -6 to -4.
    (void)scene.Wall(Vec3d{ -6.3f, 1.5f, -48.0f }, Vec3d{ 1.7f, 3.0f, 0.25f });
    const LinkedViewSelection selection = scene.Select(1);
    EXPECT_EQ(KeysOf(selection.Chosen()), (std::vector<LinkedViewKey>{ kNearerKey }));
    EXPECT_FALSE(Find(selection.Requests(), kNearerKey)->Hidden);
}

TEST(LinkedViewOcclusion, OnlyDrawnLevelGeometryHidesAnAperture)
{
    {
        WalledApertures scene;
        (void)scene.Wall(Vec3d{ -5.0f, 1.5f, -48.0f }, Vec3d{ 3.0f, 3.0f, 0.25f }, kRoom, BodyMotion::Dynamic);
        EXPECT_FALSE(Find(scene.Select(1).Requests(), kNearerKey)->Hidden) << "a moving body hides nothing";
    }
    {
        WalledApertures scene;
        (void)scene.Wall(Vec3d{ -5.0f, 1.5f, -48.0f }, Vec3d{ 3.0f, 3.0f, 0.25f }, kUnseen);
        EXPECT_FALSE(Find(scene.Select(1).Requests(), kNearerKey)->Hidden)
            << "collision in a partition the frame does not draw hides nothing";
    }
    {
        WalledApertures scene;
        scene.HideTheNearer();
        RenderQueueItem glass;
        glass.Pass = ShaderPassId::ForwardTransparent;
        glass.WorldBounds = Aabb3d::FromMinMax(Vec3d{ -8.0f, -1.5f, -48.25f }, Vec3d{ -2.0f, 4.5f, -47.75f });
        scene.Seen.AddTransparent(glass);
        EXPECT_FALSE(Find(scene.Select(1).Requests(), kNearerKey)->Hidden) << "the wall is drawn see-through";
    }
    {
        WalledApertures scene;
        scene.HideTheNearer();
        RenderQueueItem grate;
        grate.Pipeline = OpaquePipelineId::StandardLitBackMasked;
        grate.WorldBounds = Aabb3d::FromMinMax(Vec3d{ -8.0f, -1.5f, -48.25f }, Vec3d{ -2.0f, 4.5f, -47.75f });
        scene.Seen.AddOpaque(grate);
        EXPECT_FALSE(Find(scene.Select(1).Requests(), kNearerKey)->Hidden) << "the wall is drawn alpha-masked";
    }
}

// An aperture whose screen bounds need more than kApertureSightLinesPerSide lines
// along a side is never proven hidden, however solid the wall.
TEST(LinkedViewOcclusion, AnApertureTooLargeOnScreenIsNeverProvenHidden)
{
    WalledApertures scene;
    scene.HideTheNearer();
    const PhysicsQueries queries(scene.Physics);
    ApertureOcclusionInputs inputs = scene.Occlusion(queries);
    inputs.Extent = RenderExtent{ 1024, 1024 };

    // 32 pixels tall: eight lines a side at four pixels apart.
    NdcBounds atLimit;
    atLimit.Min[0] = -0.03125f;
    atLimit.Max[0] = 0.0f;
    atLimit.Min[1] = -0.03125f;
    atLimit.Max[1] = 0.03125f;
    ASSERT_EQ(ApertureSightLinesPerSide(atLimit, inputs.Extent), kApertureSightLinesPerSide);
    EXPECT_TRUE(ApertureHidden(kNearer, atLimit, kEye.Position, inputs, {}));

    // A pixel more needs a ninth.
    NdcBounds past = atLimit;
    past.Max[1] += 2.0f / 1024.0f;
    ASSERT_EQ(ApertureSightLinesPerSide(past, inputs.Extent), kApertureSightLinesPerSide + 1);
    EXPECT_FALSE(ApertureHidden(kNearer, past, kEye.Position, inputs, {}));

    NdcBounds whole;
    whole.WholeView = true;
    EXPECT_FALSE(ApertureHidden(kNearer, whole, kEye.Position, inputs, {}));
}

// The frame's views chosen through RenderViewExtraction with the frame lane serial
// and with workers: the same views, the same apertures hidden, and a hidden one past
// the cap drawn flat without counting as a drop.
TEST(LinkedViewOcclusion, ChoosesTheSameViewsSerialAndParallel)
{
    const auto choose = [](std::uint32_t workers) {
        WalledApertures scene;
        scene.HideTheNearer();
        LoggingProvider logging;
        StaticMeshCache meshes{ logging, GpuBuffers{} };
        MaterialCache materials;
        MaterialSetCache materialSets;
        JobSystem jobs(workers);
        const PhysicsQueries queries(scene.Physics);
        std::array<RenderViewFrame, kMaxRenderViews> views;
        views[kMainRenderView].Camera = kEye;
        views[kMainRenderView].DirectionProjection = kEye.Projection;
        LinkedViewFrame state;
        RenderViewExtraction extraction;
        const std::size_t records = extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{
                .Entities = scene.Entities,
                .Active = scene.Links,
                .Caches = RenderExtractCaches{ meshes, materials, materialSets },
                .Extent = kExtent,
                .Settings = LinkedViewSettings{ .MaxViews = 1 },
                .Jobs = &jobs,
                .Physics = &queries,
                .Visible = &scene.Visible,
            },
            views, state, nullptr);
        EXPECT_EQ(records, 2u);
        EXPECT_EQ(state.RequestCount(), 2u);
        EXPECT_EQ(state.OverCapCount(), 0u) << "nobody sees the hidden aperture drawn flat: no drop";
        EXPECT_EQ(views[kMainRenderView].FlatApertures.size(), 1u);
        std::vector<LinkedViewKey> chosen;
        for (const LinkedView& view : state.Views())
            chosen.push_back(view.Key);
        return chosen;
    };
    const std::vector<LinkedViewKey> serial = choose(0);
    EXPECT_EQ(serial, (std::vector<LinkedViewKey>{ kFartherKey }));
    EXPECT_EQ(choose(3), serial);
}
