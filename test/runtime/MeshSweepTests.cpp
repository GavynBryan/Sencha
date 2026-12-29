#include "DecalMarkScene.h"
#include "GeneratedVerbCall.h"
#include "LinkedViewTestScene.h"

#include <authored/AuthoredValue.h>
#include <render/MeshPushConstants.h>
#include <render/MeshSweepVerbs.h>
#include <render/MeshSweeps.h>
#include <render/extract/RenderExtractionSystem.h>
#include <render/outline/OutlineContributions.h>
#include <render/outline/OutlineFrame.h>
#include <time/SimClock.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>

namespace
{
constexpr std::uint64_t kStart = 100;
constexpr double kTick = 1.0 / 60.0;

struct SweepScene : DecalMarkScene
{
    MeshSweeps& Sweeps = Entities.AddResource<MeshSweeps>();
    EntityId Wall = PlaceWall();
    LeaseOwner Holder{ .Entity = Entities.CreateEntity(), .Key = 1 };

    void Hold(float amount, float seconds, std::uint64_t tick, Vec3d from = Vec3d::Zero())
    {
        Sweeps.Hold({ .Entity = Wall, .Sweep = { .From = from, .Amount = amount }, .Seconds = seconds }, tick, kTick, Holder);
    }

    // `seconds` after what kStart began.
    MeshSweep At(double seconds)
    {
        const double ticks = seconds / kTick;
        const double whole = std::floor(ticks + 1.0e-9);
        Sweeps.Update(Entities, { .Tick = kStart + 1 + static_cast<std::uint64_t>(whole),
                                  .Alpha = std::max(0.0, ticks - whole),
                                  .TickSeconds = kTick });
        return Sweeps.On(Wall);
    }

    RenderExtractCaches Caches() const
    {
        return { .Meshes = Meshes, .Materials = Materials, .MaterialSets = MaterialSets, .Marks = &Marks, .Sweeps = &Sweeps };
    }

    RenderQueue Drawn(double seconds, OutlineFrame* outlines = nullptr)
    {
        (void)At(seconds);
        RenderQueue queue;
        RenderExtractionSystem extraction;
        extraction.Extract(Entities, TheRoom(), Caches(), FromTheRoom(), queue, 1.0, nullptr, outlines);
        return queue;
    }

    static StoragePartitionSet TheRoom()
    {
        StoragePartitionSet room;
        room.Add(PersistentStoragePartition);
        return room;
    }
    static CameraRenderData FromTheRoom() { return LinkedViewTestScene::Eye(Vec3d(0.0f, 0.0f, 8.0f), 0.0f); }
};
} // namespace

TEST(MeshSweeps, OneGoesToItsAmountAtOnePaceAndStaysThere)
{
    SweepScene scene;
    scene.Hold(0.8f, 0.4f, kStart, Vec3d(1.0f, 2.0f, 0.0f));
    EXPECT_EQ(scene.At(0.0), MeshSweep{});
    EXPECT_NEAR(scene.At(0.1).Amount, 0.2f, 1e-4f) << "a quarter of the way at a quarter of the time";
    EXPECT_NEAR(scene.At(0.3).Amount, 0.6f, 1e-4f);
    EXPECT_NEAR(scene.At(5.0).Amount, 0.8f, 1e-4f);
    EXPECT_EQ(scene.At(5.0).From, Vec3d(1.0f, 2.0f, 0.0f));
}

TEST(MeshSweeps, HeldAgainItGoesOnFromTheAmountItShowsAndFromTheNewPoint)
{
    SweepScene scene;
    scene.Hold(1.0f, 1.0f, kStart);
    (void)scene.At(0.5);
    // As a logic graph does it: let go and taken again in one tick.
    scene.Sweeps.Release(scene.Holder, kStart + 30, kTick);
    scene.Hold(0.0f, 0.5f, kStart + 30, Vec3d(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(scene.At(0.5).Amount, 0.5f, 1e-4f);
    EXPECT_EQ(scene.At(0.5).From, Vec3d(1.0f, 0.0f, 0.0f));
    EXPECT_NEAR(scene.At(0.75).Amount, 0.25f, 1e-4f);
    EXPECT_EQ(scene.Sweeps.HeldCount(), 1u);
}

TEST(MeshSweeps, OneIsGoneOnceLetGoOrOnceItsMeshIs)
{
    SweepScene scene;
    scene.Hold(1.0f, 0.0f, kStart);
    EXPECT_FLOAT_EQ(scene.At(0.0).Amount, 1.0f);
    scene.Sweeps.Release(scene.Holder, kStart + 6, kTick);
    EXPECT_EQ(scene.At(0.1), MeshSweep{});
    EXPECT_EQ(scene.Sweeps.HeldCount(), 0u);

    scene.Hold(1.0f, 0.0f, kStart + 12);
    scene.Entities.DestroyEntity(scene.Wall);
    EXPECT_EQ(scene.At(0.3), MeshSweep{});
    EXPECT_EQ(scene.Sweeps.HeldCount(), 0u);
}

TEST(MeshSweeps, OneThatEndedBeforeTheNextFrameIsNotGoneOnFrom)
{
    SweepScene scene;
    const LeaseOwner other{ .Entity = scene.Entities.CreateEntity(), .Key = 1 };
    scene.Hold(1.0f, 1.0f, kStart);
    scene.Sweeps.Release(scene.Holder, kStart + 30, kTick);
    scene.Sweeps.Hold({ .Entity = scene.Wall, .Sweep = { .Amount = 0.25f } }, kStart + 31, kTick, other);
    scene.Hold(1.0f, 1.0f, kStart + 31);
    EXPECT_FLOAT_EQ(scene.At(31 * kTick).Amount, 0.0f) << "it starts from nothing, and over the other, which came before it";
    EXPECT_NEAR(scene.At(31 * kTick + 0.5).Amount, 0.5f, 1e-4f);
}

TEST(MeshSweeps, OfTwoHoldersTheOneThatCameLastShows)
{
    SweepScene scene;
    const LeaseOwner other{ .Entity = scene.Entities.CreateEntity(), .Key = 1 };
    scene.Hold(0.25f, 0.0f, kStart);
    scene.Sweeps.Hold({ .Entity = scene.Wall, .Sweep = { .Amount = 0.75f } }, kStart, kTick, other);
    EXPECT_FLOAT_EQ(scene.At(0.0).Amount, 0.75f);
    scene.Sweeps.Release(other, kStart + 1, kTick);
    EXPECT_FLOAT_EQ(scene.At(0.1).Amount, 0.25f);
}

TEST(MeshSweeps, OneHeldAtNothingShowsNothingAlsoOverAnother)
{
    SweepScene scene;
    const LeaseOwner other{ .Entity = scene.Entities.CreateEntity(), .Key = 1 };
    scene.Hold(0.25f, 0.0f, kStart);
    scene.Sweeps.Hold({ .Entity = scene.Wall, .Sweep = { .Amount = 0.0f } }, kStart, kTick, other);
    EXPECT_FLOAT_EQ(scene.At(0.0).Amount, 0.0f);
    EXPECT_EQ(scene.Sweeps.HeldCount(), 2u);
}

TEST(MeshSweepDraws, ItStartsWhereItStruckTheMeshWhereverThatHasMoved)
{
    SweepScene scene;
    ASSERT_TRUE(scene.Marks.Leave(scene.HoleAt(Vec3d(1.0f, 2.0f, 0.0f))));
    scene.Frame();
    scene.Hold(0.5f, 0.0f, kStart, Vec3d(1.0f, 0.5f, 0.0f));
    const Transform3f there{ Vec3d(0.0f, 1.0f, -2.0f), Quatf::FromAxisAngle(Vec3d::Up(), 0.5f), Vec3d(2.0f, 1.0f, 1.0f) };
    scene.Entities.TryGet<WorldTransform>(scene.Wall)->Value = there;

    const RenderQueue queue = scene.Drawn(0.0);
    ASSERT_EQ(queue.Opaque().size(), 1u);
    const Vec4 sweep = queue.Opaque()[0].Sweep;
    EXPECT_LT((Vec3d(sweep.X, sweep.Y, sweep.Z) - there.TransformPoint(Vec3d(1.0f, 0.5f, 0.0f))).Magnitude(), 1e-4f);
    EXPECT_FLOAT_EQ(sweep.W, 0.5f);
    for (const RenderQueueItem& mark : queue.Decals())
        EXPECT_EQ(mark.Sweep, Vec4{}) << "a mark on the mesh has a material of its own";
}

TEST(MeshSweepDraws, ARoomsPictureForReflectionsAndAnOutlineShowNone)
{
    SweepScene scene;
    scene.Entities.TryGet<StaticMeshComponent>(scene.Wall)->AffectsBakedLighting = true;
    const OutlineStyleId style = RegisterOutlineStyle(scene.Entities, "style", OutlineStyleDesc{});
    SetOutline(scene.Entities, scene.Wall, { .Owner = { .Writer = PresentationWriterId{ 1 }, .Holder = {} }, .Style = style });
    scene.Frame();
    scene.Hold(0.5f, 0.0f, kStart);
    OutlineFrame outlines;
    ExtractOutlines(scene.Entities, outlines);

    ASSERT_EQ(scene.Drawn(0.0, &outlines).Opaque().size(), 1u);
    ASSERT_EQ(outlines.QueueFor(scene.Wall)->Opaque().size(), 1u);
    EXPECT_EQ(outlines.QueueFor(scene.Wall)->Opaque()[0].Sweep, Vec4{});

    RenderQueue picture;
    RenderExtractionSystem extraction;
    extraction.ExtractStill(scene.Entities, SweepScene::TheRoom(), scene.Caches(), SweepScene::FromTheRoom(), picture);
    ASSERT_EQ(picture.Opaque().size(), 1u);
    EXPECT_EQ(picture.Opaque()[0].Sweep, Vec4{});
}

TEST(MeshSweepDraws, OnlyAShaderThatReadsItGetsItInPlaceOfItsSecondRow)
{
    const Vec4 first{ 1.0f, 2.0f, 3.0f, 4.0f };
    const Vec4 second{ 5.0f, 6.0f, 7.0f, 8.0f };
    const Vec4 sweep{ 9.0f, 10.0f, 11.0f, 0.5f };
    Material material;
    material.ShaderParams = { first, second };
    MaterialShaderType reads;
    reads.ReadsSweep = true;
    const MaterialShaderType leavesIt;

    EXPECT_EQ(ShaderParamsOf(material, &reads, sweep), (std::array{ first, sweep }));
    EXPECT_EQ(ShaderParamsOf(material, &reads, Vec4{}), (std::array{ first, Vec4{} }));
    EXPECT_EQ(ShaderParamsOf(material, &leavesIt, sweep), (std::array{ first, second }));
    EXPECT_EQ(ShaderParamsOf(material, nullptr, sweep), (std::array{ first, second }));
}

namespace
{
struct SweepVerbScene : SweepScene
{
    FixedSimulationLoop Clock{ kTick };
    MeshSweepOperations Operations{ Entities, Clock };

    VerbAdmission Step(LeaseStep step, EntityId target, double amount = 1.0, double seconds = 0.0)
    {
        AuthoredArguments arguments;
        arguments.Resize(4);
        arguments.Set(0, AuthoredValue::Entity(target));
        arguments.Set(1, AuthoredValue::Vector({ .Components = { 3.0, 2.0, 1.0, 0.0 }, .Length = 3 }));
        arguments.Set(2, AuthoredValue::Float(amount));
        arguments.Set(3, AuthoredValue::Float(seconds));
        VerbInvocation invocation;
        invocation.Owner = Holder;
        invocation.Step = step;
        invocation.Tick = kStart;
        invocation.Arguments = &arguments;
        return CallGeneratedVerb(Operations, AuthoredApiDefinition<MeshSweepOperations>::Name_Hold, invocation).Status;
    }
};
} // namespace

TEST(MeshSweepVerbs, HoldsFromAPointInTheWorldAndLetsGo)
{
    SweepVerbScene scene;
    const Transform3f placed{ Vec3d(1.0f, 1.0f, 0.0f), Quatf::FromAxisAngle(Vec3d::Up(), 1.0f), Vec3d(3.0f, 3.0f, 0.5f) };
    scene.Entities.TryGet<WorldTransform>(scene.Wall)->Value = placed;
    ASSERT_EQ(scene.Step(LeaseStep::Acquire, scene.Wall), VerbAdmission::Accepted);
    const Vec4 shown = SweepInWorld(scene.At(0.0), placed.ToMat4());
    EXPECT_LT((Vec3d(shown.X, shown.Y, shown.Z) - Vec3d(3.0f, 2.0f, 1.0f)).Magnitude(), 1e-4f);
    EXPECT_FLOAT_EQ(shown.W, 1.0f);
    EXPECT_EQ(scene.Step(LeaseStep::Release, scene.Wall), VerbAdmission::Accepted);
    EXPECT_EQ(scene.At(0.1), MeshSweep{});
}

TEST(MeshSweepVerbs, IsRefusedWhereThereIsNoMeshAndWhatItCannotReach)
{
    SweepVerbScene scene;
    EXPECT_EQ(scene.Step(LeaseStep::Acquire, scene.Entities.CreateEntity()), VerbAdmission::Refused);
    EXPECT_EQ(scene.Step(LeaseStep::Acquire, scene.Wall, 1.5), VerbAdmission::InvalidArguments);
    EXPECT_EQ(scene.Step(LeaseStep::Acquire, scene.Wall, 1.0, -1.0), VerbAdmission::InvalidArguments);
    EXPECT_EQ(scene.Sweeps.HeldCount(), 0u);
}
