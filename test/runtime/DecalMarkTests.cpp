// The life of a mark: what it lands on, when it fades, what makes it go, and what happens past each limit. Every
// frame also checks that no slot is written while a frame under way draws from it (DecalMarkScene::Frame).

#include "DecalMarkScene.h"

#include <core/console/ConsoleRegistry.h>
#include <render/decal_marks/DecalMarkCVars.h>
#include <render/decal_marks/DecalMarkReport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };

// Limits hold whatever the number of frames under way.
class DecalMarkLimits : public testing::TestWithParam<std::uint32_t>
{
};
INSTANTIATE_TEST_SUITE_P(FramesInFlight, DecalMarkLimits, testing::Values(1u, 4u),
                         [](const auto& frames) { return "With" + std::to_string(frames.param); });

bool AnyIsAt(const std::vector<DecalMarkDraw>& draws, const Vec3d& point)
{
    return std::ranges::any_of(draws, [&](const DecalMarkDraw& draw) {
        return (draw.Bounds.Center() - point).Magnitude() < 0.08f;
    });
}

// In the space of the scene's wall, whose origin is its middle.
Vec3d OnWall(const Vec3d& point)
{
    return point + Vec3d(0.0f, 0.0f, 0.1f);
}
} // namespace

TEST(DecalMarks, OneLandsOnWhatIsAtThePoint)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(1.0f, 2.0f, 0.0f))));
    scene.Frame();

    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 1u);
    const std::span<const DecalMarkDraw> on = scene.Marks.On(wall);
    ASSERT_EQ(on.size(), 1u);
    EXPECT_EQ(on[0].Opacity, 1.0f);
    EXPECT_NEAR(on[0].Bounds.Center().X, 1.0f, 1.0e-5f);
    EXPECT_NEAR(on[0].Bounds.Size().X, 0.1f, 1.0e-5f);
    ASSERT_EQ(scene.Marks.NewPieces().size(), 1u);
    EXPECT_EQ(scene.Marks.NewPieces()[0].Slot, on[0].Slot);
    EXPECT_EQ(scene.Marks.NewPieces()[0].Piece.Indices.size(), on[0].IndexCount);
    scene.Frame();
    EXPECT_TRUE(scene.Marks.NewPieces().empty());
    EXPECT_EQ(scene.Marks.LivingMarks(), 1u);
}

TEST(DecalMarks, OneWithNothingAtThePointIsGoneAtOnce)
{
    DecalMarkScene scene;
    scene.PlaceWall();
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.0f, 0.0f, 5.0f))));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().FoundNothing, 1u);
    EXPECT_EQ(scene.Marks.LastUpdate().Waiting, 0u);
    EXPECT_EQ(scene.Marks.LivingMarks(), 0u);
}

TEST(DecalMarks, TheWallBehindACrateStaysClean)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    const EntityId crate =
        scene.Place(scene.AddMesh(DecalMarkScene::Slab(Vec3d(1.0f, 1.0f, 0.04f))), Vec3d(0.0f, 0.0f, 0.02f));
    scene.MakeMovable(crate);
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.0f, 0.0f, 0.04f), crate)));
    scene.Frame();
    EXPECT_EQ(scene.Marks.On(crate).size(), 1u);
    EXPECT_TRUE(scene.Marks.On(wall).empty());
}

TEST(DecalMarks, OneWhoseTargetIsDestroyedBeforeItLandsDoesNotFallOnTheWallBehind)
{
    DecalMarkScene scene;
    scene.PlaceWall();
    const EntityId crate =
        scene.Place(scene.AddMesh(DecalMarkScene::Slab(Vec3d(1.0f, 1.0f, 0.04f))), Vec3d(0.0f, 0.0f, 0.02f));
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.0f, 0.0f, 0.04f), crate)));
    scene.Entities.DestroyEntity(crate);
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingMarks(), 0u);
    EXPECT_EQ(scene.Marks.LastUpdate().FoundNothing, 1u);
}

TEST(DecalMarks, OneAcrossTwoReceiversLiesOnBothAndGoesWithEither)
{
    DecalMarkScene scene;
    const StaticMeshHandle slab = scene.AddMesh(DecalMarkScene::Slab(Vec3d(1.0f, 1.0f, 0.2f)));
    const EntityId left = scene.Place(slab, Vec3d(-0.5f, 0.0f, -0.1f));
    const EntityId right = scene.Place(slab, Vec3d(0.5f, 0.0f, -0.1f));
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero())));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingMarks(), 1u);
    ASSERT_EQ(scene.Marks.On(left).size(), 1u);
    ASSERT_EQ(scene.Marks.On(right).size(), 1u);
    EXPECT_NEAR(scene.Marks.On(left)[0].Bounds.Size().X, 0.05f, 1.0e-5f);

    scene.Entities.DestroyEntity(right);
    scene.Frame();
    EXPECT_TRUE(scene.Marks.On(left).empty());
    EXPECT_EQ(scene.Marks.LivingPieces(), 0u);
}

TEST(DecalMarks, OneFadesAtTheEndOfItsLifetimeAndGoes)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    DecalMarkRequest hole = scene.HoleAt(Vec3d::Zero());
    hole.LifetimeSeconds = 10.0f;
    hole.FadeSeconds = 4.0f;
    ASSERT_TRUE(scene.Marks.Leave(std::move(hole)));
    scene.Seconds = 100.0;
    scene.Frame();

    const auto opacityAt = [&](double seconds) {
        scene.Seconds = 100.0 + seconds;
        scene.Frame();
        return scene.Marks.On(wall).empty() ? -1.0f : scene.Marks.On(wall)[0].Opacity;
    };
    EXPECT_EQ(opacityAt(9.9), 1.0f);
    EXPECT_NEAR(opacityAt(11.0), 0.75f, 1.0e-5f);
    EXPECT_NEAR(opacityAt(13.0), 0.25f, 1.0e-5f);
    EXPECT_EQ(opacityAt(14.0), -1.0f);
}

TEST(DecalMarks, OneMayLandPartWayThroughItsFade)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    DecalMarkRequest hole = scene.HoleAt(Vec3d::Zero());
    hole.LifetimeSeconds = 2.0f;
    hole.FadeSeconds = 4.0f;
    hole.AgeSeconds = 5.0f;
    ASSERT_TRUE(scene.Marks.Leave(std::move(hole)));
    scene.Frame();
    ASSERT_EQ(scene.Marks.On(wall).size(), 1u);
    EXPECT_NEAR(scene.Marks.On(wall)[0].Opacity, 0.25f, 1.0e-5f);
}

TEST(DecalMarks, NothingAgesWhileTheGameIsPaused)
{
    DecalMarkScene scene;
    const EntityId wall = scene.PlaceWall();
    DecalMarkRequest hole = scene.HoleAt(Vec3d::Zero());
    hole.LifetimeSeconds = 1.0f;
    hole.FadeSeconds = 1.0f;
    ASSERT_TRUE(scene.Marks.Leave(std::move(hole)));
    scene.Frame();
    scene.Seconds = 1.5;
    for (int frame = 0; frame < 500; ++frame)
        scene.Frame();
    ASSERT_EQ(scene.Marks.On(wall).size(), 1u);
    EXPECT_NEAR(scene.Marks.On(wall)[0].Opacity, 0.5f, 1.0e-5f);
}

TEST(DecalMarks, OneWithNoLifetimeStays)
{
    DecalMarkScene scene;
    scene.PlaceWall();
    DecalMarkRequest hole = scene.HoleAt(Vec3d::Zero());
    hole.FadeSeconds = 5.0f;
    ASSERT_TRUE(scene.Marks.Leave(std::move(hole)));
    scene.Frame();
    scene.Seconds = 1.0e6;
    scene.Frame();
    ASSERT_EQ(scene.Drawn().size(), 1u);
    EXPECT_EQ(scene.Drawn()[0].Opacity, 1.0f);
}

TEST(DecalMarks, TheyGoWithTheZoneTheirReceiverIsIn)
{
    DecalMarkScene scene;
    const StaticMeshHandle slab = scene.AddMesh(DecalMarkScene::Slab(Vec3d::One()));
    scene.Place(slab, Vec3d::Zero(), kRoom);
    const EntityId kept = scene.Place(slab, Vec3d(5.0f, 0.0f, 0.0f), kHall);
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.0f, 0.0f, 0.5f))));
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(5.0f, 0.0f, 0.5f))));
    scene.Frame();
    ASSERT_EQ(scene.Marks.LivingMarks(), 2u);
    scene.Entities.DestroyPartition(kRoom);
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingMarks(), 1u);
    EXPECT_EQ(scene.Marks.On(kept).size(), 1u);
}

TEST(DecalMarks, ACrateCarriedToAnotherZoneKeepsItsHoles)
{
    DecalMarkScene scene;
    const EntityId crate = scene.Place(scene.AddMesh(DecalMarkScene::Slab(Vec3d::One())), Vec3d::Zero(), kRoom);
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.0f, 0.0f, 0.5f), crate)));
    scene.Frame();
    ASSERT_TRUE(scene.Entities.MoveEntityToPartition(crate, kHall));
    scene.Entities.TryGet<WorldTransform>(crate)->Value.Position = Vec3d(300.0f, 0.0f, 0.0f);
    scene.Entities.DestroyPartition(kRoom);
    scene.Frame();
    EXPECT_EQ(scene.Marks.On(crate).size(), 1u);
}

TEST(DecalMarks, OneGoesWhenItsReceiversMeshIsReloadedOrChanged)
{
    DecalMarkScene scene;
    const MeshGeometry slab = DecalMarkScene::Slab(Vec3d::One());
    const StaticMeshHandle mesh = scene.AddMesh(slab);
    const EntityId crate = scene.Place(mesh, Vec3d::Zero());
    const auto leave = [&] {
        ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.0f, 0.0f, 0.5f), crate)));
        scene.Frame();
        ASSERT_EQ(scene.Marks.LivingMarks(), 1u);
    };
    leave();
    ASSERT_TRUE(scene.Meshes.ReloadInPlace("asset://mesh1.smesh", DecalMarkScene::Resident(slab), MeshTriangles(slab)));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingMarks(), 0u);

    leave();
    scene.Entities.TryGet<StaticMeshComponent>(crate)->Mesh = scene.AddMesh(slab);
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingMarks(), 0u);
}

TEST(DecalMarks, ClearingThemLetsGoOfTheirMaterialAndNotOfSlotsUnderWay)
{
    DecalMarkScene scene;
    scene.Marks.MaxPieces = 8;
    scene.PlaceWall();
    scene.FillWall(8);
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero())));
    ASSERT_TRUE(scene.Materials.Find("asset://hole.smat").IsValid());
    scene.Materials.Release(scene.Materials.Find("asset://hole.smat")); // the scene's own hold
    scene.Marks.Clear();
    EXPECT_FALSE(scene.Materials.Find("asset://hole.smat").IsValid());
    EXPECT_EQ(scene.Marks.LivingPieces(), 0u);
    EXPECT_TRUE(scene.Drawn().empty());

    Material decal;
    decal.AlphaMode = MaterialAlphaMode::Decal;
    (void)scene.Materials.Register("asset://hole.smat", decal);
    // Every slot there is, wanted at once: Frame checks none of the frames under way.
    scene.FillWall(kMostWaitingMarks);
    EXPECT_EQ(scene.Marks.LivingMarks(), 8u);
}

TEST_P(DecalMarkLimits, PastTheMostPiecesTheOldestGoes)
{
    DecalMarkScene scene(GetParam());
    scene.PlaceWall();
    scene.FillWall(kDefaultMaxDecalPieces);
    EXPECT_EQ(scene.Marks.LivingPieces(), kDefaultMaxDecalPieces);
    EXPECT_TRUE(AnyIsAt(scene.Drawn(), OnWall(DecalMarkScene::Apart(0)))) << "at the limit all stay";

    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(DecalMarkScene::Apart(kDefaultMaxDecalPieces))));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().WentForRoom, 1u);
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 1u);
    EXPECT_EQ(scene.Marks.LivingPieces(), kDefaultMaxDecalPieces);
    EXPECT_FALSE(AnyIsAt(scene.Drawn(), OnWall(DecalMarkScene::Apart(0))));
    EXPECT_TRUE(AnyIsAt(scene.Drawn(), OnWall(DecalMarkScene::Apart(1))));
    EXPECT_TRUE(AnyIsAt(scene.Drawn(), OnWall(DecalMarkScene::Apart(kDefaultMaxDecalPieces))));
}

TEST(DecalMarks, TheMostPiecesCanFallWhileTheGameRunsAndNotRisePastWhereItStarted)
{
    DecalMarkScene scene;
    scene.Marks.MaxPieces = 20;
    scene.PlaceWall();
    scene.FillWall(20);
    const std::uint32_t slots = scene.Marks.SlotCount();
    EXPECT_EQ(slots, 20u + kMostNewDecalPieces * scene.FramesInFlight);

    scene.Marks.MaxPieces = 5;
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingPieces(), 5u);
    EXPECT_TRUE(AnyIsAt(scene.Drawn(), OnWall(DecalMarkScene::Apart(19)))) << "the newest stay";

    scene.Marks.MaxPieces = 1000;
    scene.FillWall(60);
    EXPECT_EQ(scene.Marks.LivingPieces(), 20u);
    EXPECT_EQ(scene.Marks.SlotCount(), slots);

    scene.Marks.MaxPieces = 0;
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero())));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingPieces(), 0u);
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 0u);
}

TEST(DecalMarks, OneOfMorePiecesThanMayLiveGoesForRoomAndTakesNoOtherWithIt)
{
    DecalMarkScene scene;
    scene.Marks.MaxPieces = 1;
    const StaticMeshHandle slab = scene.AddMesh(DecalMarkScene::Slab(Vec3d(1.0f, 1.0f, 0.2f)));
    const EntityId left = scene.Place(slab, Vec3d(-0.5f, 0.0f, -0.1f));
    scene.Place(slab, Vec3d(0.5f, 0.0f, -0.1f));
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(-0.5f, 0.0f, 0.0f))));
    scene.Frame();
    ASSERT_EQ(scene.Marks.On(left).size(), 1u);

    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero())));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 0u);
    EXPECT_EQ(scene.Marks.LastUpdate().WentForRoom, 1u);
    EXPECT_EQ(scene.Marks.LastUpdate().RefusedDetailed, 0u) << "decals.max_pieces is the limit it met";
    EXPECT_EQ(scene.Marks.On(left).size(), 1u);
}

TEST_P(DecalMarkLimits, PastTheMostOverlapTheOldestOfThatPileGoes)
{
    DecalMarkScene scene(GetParam());
    scene.PlaceWall();
    const Vec3d elsewhere(3.0f, 0.0f, 0.0f);
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(elsewhere)));
    scene.Frame();
    std::vector<std::uint32_t> order;
    for (std::uint32_t mark = 0; mark < kDefaultMaxDecalOverlap; ++mark)
    {
        ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.01f * static_cast<float>(mark), 0.0f, 0.0f))));
        scene.Frame();
        EXPECT_EQ(scene.Marks.LastUpdate().WentFromPile, 0u);
    }
    EXPECT_EQ(scene.Marks.LivingMarks(), 1u + kDefaultMaxDecalOverlap);

    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero())));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().WentFromPile, 1u);
    EXPECT_EQ(scene.Marks.LivingMarks(), 1u + kDefaultMaxDecalOverlap);
    for (const DecalMarkDraw& draw : scene.Drawn())
        order.push_back(draw.LandingOrder);
    std::ranges::sort(order);
    EXPECT_EQ(order, (std::vector<std::uint32_t>{ 1, 3, 4, 5, 6 })) << "the older one elsewhere is not of the pile";
}

TEST(DecalMarks, OnesHalfTheSmallersWidthApartDoNotCountAsAPile)
{
    DecalMarkScene scene;
    scene.Marks.MaxOverlap = 1;
    scene.PlaceWall();
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero(), {}, 1.0f)));
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.051f, 0.0f, 0.0f))));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingMarks(), 2u) << "a hole in a scorch, off its middle";
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(0.002f, 0.0f, 0.0f))));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LivingMarks(), 1u) << "one nearer than half its width to both";
}

TEST_P(DecalMarkLimits, PastAFramesShareTheRestWaitForTheNext)
{
    DecalMarkScene scene(GetParam());
    scene.PlaceWall();
    for (std::uint32_t mark = 0; mark < kMostNewDecalPieces + 1; ++mark)
        ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(DecalMarkScene::Apart(mark))));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, kMostNewDecalPieces);
    EXPECT_EQ(scene.Marks.LastUpdate().Waiting, 1u);
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 1u);
    EXPECT_EQ(scene.Marks.LivingMarks(), kMostNewDecalPieces + 1u);
}

TEST_P(DecalMarkLimits, PastTheMostWaitingOneIsRefused)
{
    DecalMarkScene scene(GetParam());
    scene.PlaceWall();
    for (std::size_t mark = 0; mark < kMostWaitingMarks; ++mark)
        ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(DecalMarkScene::Apart(mark))));
    EXPECT_FALSE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero())));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().RefusedWaiting, 1u);
    scene.LandAll();
    EXPECT_EQ(scene.Marks.LastUpdate().RefusedWaiting, 0u);
    EXPECT_EQ(scene.Marks.LivingMarks(), kMostWaitingMarks);
}

TEST_P(DecalMarkLimits, OptionalOnesLiveOnlyInTheRoomWantedOnesLeave)
{
    DecalMarkScene scene(GetParam());
    scene.Marks.MaxPieces = 10;
    scene.PlaceWall();
    scene.FillWall(8);
    const Vec3d older = DecalMarkScene::Apart(20);
    const Vec3d newer = DecalMarkScene::Apart(21);
    const Vec3d newest = DecalMarkScene::Apart(22);
    ASSERT_TRUE(scene.Marks.Leave(scene.OptionalHoleAt(older)));
    ASSERT_TRUE(scene.Marks.Leave(scene.OptionalHoleAt(newer)));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().WentForRoom, 0u) << "ten fit";

    ASSERT_TRUE(scene.Marks.Leave(scene.OptionalHoleAt(newest)));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().WentForRoom, 1u);
    EXPECT_FALSE(AnyIsAt(scene.Drawn(), OnWall(older))) << "the oldest optional one, though eight wanted ones are older";
    EXPECT_TRUE(AnyIsAt(scene.Drawn(), OnWall(newest)));

    for (std::size_t wanted = 8; wanted < 10; ++wanted)
        ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(DecalMarkScene::Apart(wanted))));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().WentForRoom, 2u);
    ASSERT_TRUE(scene.Marks.Leave(scene.OptionalHoleAt(newest)));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 0u) << "wanted ones fill it";
    EXPECT_EQ(scene.Marks.LastUpdate().WentForRoom, 1u);
    for (std::size_t wanted = 0; wanted < 10; ++wanted)
        EXPECT_TRUE(AnyIsAt(scene.Drawn(), OnWall(DecalMarkScene::Apart(wanted)))) << wanted;
    ASSERT_TRUE(scene.Marks.Leave(scene.OptionalHoleAt(Vec3d(0.0f, 0.0f, 50.0f))));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().FoundNothing, 0u) << "with no room for it, what it would lie on is not looked for";

    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(newest)));
    scene.Frame();
    EXPECT_FALSE(AnyIsAt(scene.Drawn(), OnWall(DecalMarkScene::Apart(0)))) << "among wanted ones the oldest goes";
}

TEST_P(DecalMarkLimits, OptionalOnesOverAWantedOneLeaveIt)
{
    DecalMarkScene scene(GetParam());
    scene.Marks.MaxOverlap = 2;
    const EntityId wall = scene.PlaceWall();
    const auto landingOrders = [&] {
        std::vector<std::uint32_t> orders;
        for (const DecalMarkDraw& draw : scene.Marks.On(wall))
            orders.push_back(draw.LandingOrder);
        std::ranges::sort(orders);
        return orders;
    };
    const auto leave = [&](DecalMarkRequest hole) {
        ASSERT_TRUE(scene.Marks.Leave(std::move(hole)));
        scene.Frame();
    };
    leave(scene.HoleAt(Vec3d::Zero()));
    leave(scene.OptionalHoleAt(Vec3d::Zero()));
    leave(scene.OptionalHoleAt(Vec3d::Zero()));
    EXPECT_EQ(landingOrders(), (std::vector<std::uint32_t>{ 1, 3 })) << "the older optional one went";

    leave(scene.HoleAt(Vec3d::Zero()));
    EXPECT_EQ(landingOrders(), (std::vector<std::uint32_t>{ 1, 4 }));
    leave(scene.OptionalHoleAt(Vec3d::Zero()));
    EXPECT_EQ(scene.Marks.LastUpdate().WentFromPile, 1u);
    EXPECT_EQ(landingOrders(), (std::vector<std::uint32_t>{ 1, 4 })) << "the pile is all wanted ones";
}

TEST_P(DecalMarkLimits, AWantedOneWaitsBehindNoOptionalOne)
{
    DecalMarkScene scene(GetParam());
    scene.PlaceWall();
    for (std::size_t mark = 0; mark < kMostWaitingMarks; ++mark)
        ASSERT_TRUE(scene.Marks.Leave(scene.OptionalHoleAt(DecalMarkScene::Apart(mark))));
    EXPECT_FALSE(scene.Marks.Leave(scene.OptionalHoleAt(Vec3d::Zero())));

    const Vec3d shot = DecalMarkScene::Apart(kMostWaitingMarks);
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(shot))) << "an optional one gives up its place in the queue";
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().RefusedWaiting, 2u);
    EXPECT_TRUE(AnyIsAt(scene.Drawn(), OnWall(shot))) << "and it is among the frame's share at once";
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, kMostNewDecalPieces);
    scene.LandAll();
    EXPECT_EQ(scene.Marks.LivingMarks(), kMostWaitingMarks);
}

TEST_P(DecalMarkLimits, PastTheMostPiecesInAMarkItIsRefused)
{
    constexpr int kFlakesInSlot = kDecalSlotVertices / 3;
    constexpr int kMostFlakes = kFlakesInSlot * static_cast<int>(kMostPiecesInMark);
    const Vec3d elsewhere(20.0f, 0.0f, 0.0f);
    DecalMarkScene scene(GetParam());
    scene.Place(scene.AddMesh(DecalMarkScene::Flakes(kMostFlakes)), Vec3d::Zero());
    scene.Place(scene.AddMesh(DecalMarkScene::Flakes(kMostFlakes + 1)), elsewhere);
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d::Zero(), {}, 3.0f)));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 1u);
    EXPECT_EQ(scene.Marks.LivingPieces(), kMostPiecesInMark);

    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(elsewhere, {}, 3.0f)));
    scene.Frame();
    EXPECT_EQ(scene.Marks.LastUpdate().RefusedDetailed, 1u);
    EXPECT_EQ(scene.Marks.LivingMarks(), 1u) << "and none went to make room for it";
}

TEST_P(DecalMarkLimits, ACrowdOfThemDyingMakesNoNewOneWait)
{
    DecalMarkScene scene(GetParam());
    scene.PlaceWall();
    scene.FillWall(kDefaultMaxDecalPieces, 1.0f);
    for (int round = 0; round < 6; ++round)
    {
        scene.Seconds += 2.0; // all that stand die in this frame
        for (std::uint32_t mark = 0; mark < kMostNewDecalPieces; ++mark)
        {
            DecalMarkRequest hole = scene.HoleAt(DecalMarkScene::Apart(mark));
            hole.LifetimeSeconds = 1.0f;
            ASSERT_TRUE(scene.Marks.Leave(std::move(hole)));
        }
        scene.Frame();
        ASSERT_EQ(scene.Marks.LastUpdate().Landed, kMostNewDecalPieces) << "round " << round;
        ASSERT_EQ(scene.Marks.LivingPieces(), kMostNewDecalPieces);
    }
}

TEST_P(DecalMarkLimits, FramesWithNoImageMakeNewOnesWaitAndLoseNone)
{
    DecalMarkScene scene(GetParam());
    scene.Marks.MaxPieces = 100;
    scene.PlaceWall();
    scene.FillWall(100);
    std::uint32_t landed = 0;
    std::uint32_t left = 0;
    for (int frame = 0; frame < 20; ++frame)
    {
        for (int mark = 0; mark < 20; ++mark)
            left += scene.Marks.Leave(scene.HoleAt(DecalMarkScene::Apart(left % 700))) ? 1u : 0u;
        scene.FrameWithoutImage();
        landed += scene.Marks.LastUpdate().Landed;
    }
    EXPECT_EQ(scene.Marks.LastUpdate().Landed, 0u) << "no slot is left";
    EXPECT_EQ(scene.Marks.LastUpdate().Waiting, kMostWaitingMarks);

    do
    {
        scene.Frame();
        landed += scene.Marks.LastUpdate().Landed;
    } while (scene.Marks.LastUpdate().Waiting > 0);
    EXPECT_EQ(landed, left);
}

TEST(DecalMarkReport, SaysOnceWhenALimitIsReachedAndOnceWhenItHasRoom)
{
    LoggingProvider logging;
    CapturedLog& log = logging.AddSink<CapturedLog>();
    DecalMarkReport report;
    const DecalMarkStats full{ .WentForRoom = 2, .RefusedDetailed = 1 };
    for (int frame = 0; frame < 10; ++frame)
        report.Note(full, &logging.GetLogger<DecalMarks>());
    EXPECT_EQ(log.Warnings().size(), 2u);
    EXPECT_EQ(log.Count("decals.max_pieces reached"), 1u);
    for (int frame = 0; frame < 1000; ++frame)
        report.Note({}, &logging.GetLogger<DecalMarks>());
    EXPECT_EQ(log.Warnings().size(), 2u);
    EXPECT_EQ(log.Count("decals.max_pieces has room again, after 10 frames and 20 marks gone"), 1u);
}

TEST(DecalMarkCVars, SetTheLimitsOfTheWorldsMarks)
{
    World world;
    ConsoleRegistry console;
    RegisterDecalMarks(world, console, 2);
    const DecalMarks& marks = world.GetResource<DecalMarks>();
    EXPECT_EQ(marks.MaxPieces, kDefaultMaxDecalPieces);
    EXPECT_EQ(marks.MaxOverlap, kDefaultMaxDecalOverlap);
    const auto set = [&](const char* name, std::int64_t value) {
        ASSERT_TRUE(console.SetCVar(name, value, { "test" }, ConsolePhase::GameplayStarted).Succeeded());
    };
    set("decals.max_pieces", 12);
    set("decals.max_overlap", 2);
    EXPECT_EQ(marks.MaxPieces, 12u);
    EXPECT_EQ(marks.MaxOverlap, 2u);
}
