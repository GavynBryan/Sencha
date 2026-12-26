#include "LinkedViewTestScene.h"

#include <core/config/GraphicsConfig.h>
#include <graphics/FrameScratchRing.h>
#include <graphics/GpuFrameScratch.h>
#include <render/FrameComposition.h>
#include <render/LinkedViewDrawPlan.h>
#include <render/LinkedViewFrame.h>
#include <render/MeshInstanceData.h>
#include <render/MeshViewUniforms.h>
#include <render/ViewScratchNeeds.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <numeric>
#include <span>
#include <vector>

#include <gtest/gtest.h>

using namespace LinkedViewTestScene;

// Which of the chosen views draw and in what order they record, without a device:
// LinkedViewDrawPlan decides each view against the frame scratch and its target,
// then declares the drawn ones into a FrameComposition.
namespace
{
// The view uniform block as the forward pass takes it: 7632 bytes on a 256-byte boundary.
constexpr std::uint64_t kBlock = 7680;

ScratchPoolBudgets MainViewFloor(std::uint64_t floor)
{
    ScratchPoolBudgets pools{};
    pools[static_cast<std::size_t>(ScratchPool::MainView)].Floor = floor;
    return pools;
}

ScratchNeed Need(std::uint64_t mainView, std::uint64_t world, std::uint64_t optional)
{
    ScratchNeed need{};
    need[static_cast<std::size_t>(ScratchPool::MainView)] = mainView;
    need[static_cast<std::size_t>(ScratchPool::World)] = world;
    need[static_cast<std::size_t>(ScratchPool::Optional)] = optional;
    return need;
}

ScratchRoom Unlimited()
{
    ScratchRoom room;
    room.SharedLeft = UINT64_MAX / 2;
    return room;
}

// The chosen views of one frame, a target for every slot but the failing ones, and the
// slots each record body ran for.
struct PlannedFrame
{
    LinkedViewFrame Frame;
    LinkedViewDrawPlan Plan;
    FrameComposition Composition;
    RenderViewRecords Records;
    std::vector<std::size_t> TargetFails;
    std::vector<std::size_t> Acquired;
    std::vector<std::size_t> Ran;

    struct SlotBody
    {
        PlannedFrame* Owner = nullptr;
        std::size_t Slot = 0;
    };
    std::array<SlotBody, kMaxLinkedViews> SlotBodies{};
    std::array<FrameViewRecord, kMaxLinkedViews> Bodies{};

    PlannedFrame(std::initializer_list<std::size_t> parents)
        : PlannedFrame(std::span<const std::size_t>(parents.begin(), parents.size()))
    {
    }

    // `parents` names the record each view is seen in, in the order chosen.
    explicit PlannedFrame(std::span<const std::size_t> parents)
    {
        Frame.BeginFrame();
        std::uint64_t link = 1;
        for (const std::size_t parent : parents)
        {
            const LinkedViewKey key{ LinkId{ link++ }, DockSide::A };
            EXPECT_NE(Frame.AddView(LinkedViewRequest{ .Key = key, .Path = ExtendPath({}, key) }, parent,
                                    PixelRect{ .Width = 8, .Height = 8 }),
                      nullptr);
            (void)Records.AddLinked();
        }
        for (std::size_t slot = 0; slot < kMaxLinkedViews; ++slot)
        {
            SlotBodies[slot] = SlotBody{ this, slot };
            Bodies[slot] = FrameViewRecord{ [](void* self, const RenderFrame&, const FrameView&) {
                                                const SlotBody& body = *static_cast<const SlotBody*>(self);
                                                body.Owner->Ran.push_back(body.Slot);
                                            },
                                             &SlotBodies[slot] };
        }
    }

    void Decide(const ScratchRoom& room, const LinkedViewScratchNeeds& main, std::span<const LinkedViewScratchNeeds> needs)
    {
        Plan.Decide(Frame.Views(), room, main, needs,
                    LinkedViewTargetSource{
                        .Acquire = [](void* self, std::size_t slot) -> std::optional<LinkedViewTarget> {
                            auto& frame = *static_cast<PlannedFrame*>(self);
                            frame.Acquired.push_back(slot);
                            if (std::ranges::find(frame.TargetFails, slot) != frame.TargetFails.end())
                                return std::nullopt;
                            return LinkedViewTarget{ .Id = RenderTargetId{ static_cast<std::uint32_t>(slot + 1), 1 },
                                                     .Extent = RenderExtent{ 64, 32 },
                                                     .Bindless = static_cast<std::uint32_t>(100 + slot) };
                        },
                        .Self = this,
                    });
    }

    void Record()
    {
        Composition.Clear();
        Plan.Declare(Frame.Views(), Records, Bodies, Composition);
        Composition.Execute(RenderFrame{});
    }

    [[nodiscard]] LinkedViewAdmission AdmissionOf(std::size_t slot) const
    {
        return Plan.AdmissionOf(Frame.Views()[slot]);
    }
};

std::array<LinkedViewScratchNeeds, kMaxLinkedViews> NoNeeds()
{
    return {};
}

[[nodiscard]] RenderQueueItem ItemOfPass(ShaderPassId pass)
{
    RenderQueueItem item;
    item.Pass = pass;
    return item;
}
} // namespace

TEST(ScratchRoom, SharedSpaceIsCountedOnceAcrossPools)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = 100;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::World)] = 100;
    room.SharedLeft = 50;
    EXPECT_TRUE(FitsScratch(room, Need(100, 100, 50)));
    // Each pool alone would fit beside the shared 50; together they need 60 of it.
    EXPECT_FALSE(FitsScratch(room, Need(130, 130, 0)));
    EXPECT_TRUE(FitsScratch(room, Need(125, 125, 0)));
}

TEST(ScratchRoom, TheRingReportsWhatItsFloorsAndSharedSpaceStillHold)
{
    FrameScratchRing ring(1, 4096, MainViewFloor(1024));
    ring.BeginFrame();
    ASSERT_TRUE(ring.Allocate(512, 256, ScratchPool::MainView).IsValid());
    ASSERT_TRUE(ring.Allocate(1024, 256, ScratchPool::Optional).IsValid());
    const ScratchRoom room = ring.Room();
    EXPECT_EQ(room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)], 512u);
    EXPECT_EQ(room.SharedLeft, 4096u - 1024u - 1024u);
}

// Linked views record before the main view: each is admitted beside the whole
// of the main view and of every view admitted before it, and sheds its own
// optional work before the main view loses any.
TEST(LinkedViewScratch, ViewsAreAdmittedBesideTheMainViewAndTheViewsBeforeThem)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = 3 * kBlock;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::World)] = 8000;
    room.SharedLeft = 6000;
    const LinkedViewScratchNeeds main{ .Essential = Need(kBlock, 6000, 0), .Optional = Need(0, 0, 3000) };
    const std::array<LinkedViewScratchNeeds, 4> views{ {
        { .Essential = Need(kBlock, 1000, 0), .Optional = Need(0, 0, 2000) },
        // Fits alone; beside the first view's optional work it does not, so it sheds its own.
        { .Essential = Need(kBlock, 1000, 0), .Optional = Need(0, 0, 1500) },
        // No uniform block left in the floor or the shared space beside the three before it.
        { .Essential = Need(kBlock, 0, 0), .Optional = Need(0, 0, 0) },
        { .Essential = Need(0, 500, 0), .Optional = Need(0, 0, 0) },
    } };
    PlannedFrame frame{ kMainRenderView, kMainRenderView, kMainRenderView, kMainRenderView };
    frame.Decide(room, main, views);
    EXPECT_EQ(frame.AdmissionOf(0), LinkedViewAdmission::Whole);
    EXPECT_EQ(frame.AdmissionOf(1), LinkedViewAdmission::WithoutOptional);
    EXPECT_EQ(frame.AdmissionOf(2), LinkedViewAdmission::Dropped);
    EXPECT_EQ(frame.Frame.Views()[2].Outcome, LinkedViewOutcome::NoScratch);
    EXPECT_EQ(frame.AdmissionOf(3), LinkedViewAdmission::Whole);
    EXPECT_EQ(frame.Acquired, (std::vector<std::size_t>{ 0, 1, 3 })) << "no target for a view without scratch";

    // Whatever was admitted, the main view's whole need still fits after it.
    ScratchNeed taken = CombinedNeed(main.Essential, main.Optional);
    for (std::size_t view = 0; view < views.size(); ++view)
    {
        if (frame.AdmissionOf(view) != LinkedViewAdmission::Dropped)
            taken = CombinedNeed(taken, views[view].Essential);
        if (frame.AdmissionOf(view) == LinkedViewAdmission::Whole)
            taken = CombinedNeed(taken, views[view].Optional);
    }
    EXPECT_TRUE(FitsScratch(room, taken));
}

// A view seen inside another shows on that view's surface, which a view drawn without its
// optional work still has. Inside a dropped one it has nowhere to show and takes no scratch,
// so the views after it keep the room.
TEST(LinkedViewScratch, AViewInsideADroppedOneIsDroppedWithoutTakingScratch)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = 4 * kBlock;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::World)] = 4000;
    room.SharedLeft = 0;
    const LinkedViewScratchNeeds main{ .Essential = Need(kBlock, 1000, 0) };
    const std::array<LinkedViewScratchNeeds, 5> views{ {
        // No optional room at all.
        { .Essential = Need(kBlock, 1000, 0), .Optional = Need(0, 0, 100) },
        { .Essential = Need(kBlock, 1000, 0) },
        { .Essential = Need(kBlock, 2000, 0) },
        // Would take the last block the fifth needs.
        { .Essential = Need(kBlock, 1000, 0) },
        { .Essential = Need(kBlock, 1000, 0) },
    } };
    PlannedFrame frame{ kMainRenderView, 1, kMainRenderView, 3, kMainRenderView };
    frame.Decide(room, main, views);
    EXPECT_EQ(frame.AdmissionOf(0), LinkedViewAdmission::WithoutOptional);
    EXPECT_EQ(frame.AdmissionOf(1), LinkedViewAdmission::Whole) << "inside the first";
    EXPECT_EQ(frame.Frame.Views()[2].Outcome, LinkedViewOutcome::NoScratch);
    EXPECT_EQ(frame.Frame.Views()[3].Outcome, LinkedViewOutcome::ParentNotDrawn);
    EXPECT_EQ(frame.AdmissionOf(4), LinkedViewAdmission::Whole) << "the dropped view took none of the room";
}

// The wall behind a surface is cut away, so a view drawn at all is drawn with its surfaces.
TEST(LinkedViewScratch, AViewsSurfacesAreNotAmongWhatItCanBeDrawnWithout)
{
    const RenderViewFrame empty;
    const LinkedViewScratchNeeds without = ScratchNeedsOf(empty, 0, 256);
    const LinkedViewScratchNeeds with = ScratchNeedsOf(empty, 3, 256);
    EXPECT_EQ(with.Optional, without.Optional);
    std::uint64_t grownBy = 0;
    for (std::size_t pool = 0; pool < with.Essential.size(); ++pool)
        grownBy += with.Essential[pool] - without.Essential[pool];
    EXPECT_GE(grownBy, 3 * sizeof(LinkedViewSurfaceInstance));
}

// The surfaces fill the holes the cut walls leave, so work that takes the shared bytes first, and
// the instance stream after them, leave them what the default floor holds.
TEST(LinkedViewScratch, OptionalWorkThatFillsTheSliceLeavesTheSurfacesTheirRoom)
{
    constexpr std::uint64_t instanceBytes = 80;
    constexpr std::uint64_t instanceFloorBytes = 400 * 1024;
    constexpr std::uint64_t surfaceBytes = kMaxOpeningCuts * sizeof(LinkedViewSurfaceInstance);
    const EngineGraphicsConfig config;
    ScratchPoolBudgets pools{};
    pools[static_cast<std::size_t>(ScratchPool::World)].Floor = config.ScratchWorldFloorBytes;
    FrameScratchRing ring(1, config.FrameScratchBytesPerFrame, pools);
    ring.BeginFrame();

    while (ring.Allocate(1024, GpuFrameScratch::kVertexAlignment, PoolOf(ScratchTag::ParticleInstances)).IsValid())
    {
    }
    ASSERT_FALSE(ring.Allocate(1, 1, PoolOf(ScratchTag::ParticleInstances)).IsValid());

    EXPECT_TRUE(
        ring.Allocate(surfaceBytes, GpuFrameScratch::kVertexAlignment, PoolOf(ScratchTag::LinkedViewSurfaces)).IsValid());
    const FrameScratchRing::Grant instances = ring.AllocateElements(
        UINT32_MAX, instanceBytes, GpuFrameScratch::kVertexAlignment, PoolOf(ScratchTag::ForwardInstanceData));
    EXPECT_EQ(instances.Bytes / instanceBytes * instanceBytes, instanceFloorBytes)
        << "the surfaces took room the instance stream was guaranteed";
}

TEST(LinkedViewScratch, AParentNamedAfterItsChildIsNeverOne)
{
    std::array<LinkedView, 2> views{};
    views[0].Record = 1;
    views[0].Parent = 2;
    views[1].Record = 2;
    LinkedViewDrawPlan plan;
    plan.Decide(views, Unlimited(), {}, NoNeeds(), LinkedViewTargetSource{});
    EXPECT_EQ(views[0].Outcome, LinkedViewOutcome::ParentNotDrawn);
    EXPECT_EQ(views[1].Outcome, LinkedViewOutcome::NoTarget) << "the main view's child, with no target source";
}

TEST(LinkedViewScratch, AMainViewThatFillsTheSliceAdmitsNoView)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = kBlock;
    room.SharedLeft = 0;
    const std::array<LinkedViewScratchNeeds, 1> views{ { { .Essential = Need(kBlock, 0, 0) } } };
    PlannedFrame frame{ kMainRenderView };
    frame.Decide(room, { .Essential = Need(kBlock, 0, 0) }, views);
    EXPECT_EQ(frame.AdmissionOf(0), LinkedViewAdmission::Dropped);
    EXPECT_EQ(frame.Frame.Views()[0].Outcome, LinkedViewOutcome::NoScratch);
}

TEST(ViewScratch, ViewsBesideTheMainViewFitWholeOrNotAtAll)
{
    constexpr std::uint64_t uniformAlignment = 256;
    std::array<RenderViewFrame, 2> faces;
    faces[1].Queue.Add(ItemOfPass(ShaderPassId::ForwardDecal));
    const LinkedViewScratchNeeds main{ .Essential = Need(kBlock, 1000, 0), .Optional = Need(0, 0, 100) };

    ScratchNeed all = CombinedNeed(main.Essential, main.Optional);
    for (const RenderViewFrame& face : faces)
    {
        const LinkedViewScratchNeeds needs = ScratchNeedsOf(face, 0, uniformAlignment);
        all = CombinedNeed(all, CombinedNeed(needs.Essential, needs.Optional));
    }
    ScratchRoom room;
    room.SharedLeft = std::accumulate(all.begin(), all.end(), std::uint64_t{ 0 });
    EXPECT_TRUE(FitsBesideMainView(room, main, faces, uniformAlignment));
    --room.SharedLeft;
    EXPECT_FALSE(FitsBesideMainView(room, main, faces, uniformAlignment));
}

// The floor is a number of views: growing the view block without raising it would take a
// guaranteed view away.
TEST(LinkedViewScratch, TheDefaultViewFloorHoldsTheMainViewAndThreeLinkedViews)
{
    constexpr std::uint64_t uniformAlignment = 256;
    RenderViewFrame blended;
    blended.Queue.Add(ItemOfPass(ShaderPassId::ForwardTransparent));
    blended.Queue.Add(ItemOfPass(ShaderPassId::ForwardDecal));
    LinkedViewScratchNeeds needs = ScratchNeedsOf(blended, 0, uniformAlignment);
    // The instances are the other pools' matter.
    needs.Essential[static_cast<std::size_t>(ScratchPool::World)] = 0;
    needs.Optional = {};
    const std::uint64_t floor = EngineGraphicsConfig{}.ScratchViewFloorBytes;
    EXPECT_EQ(floor / needs.Essential[static_cast<std::size_t>(ScratchPool::MainView)], 4u);

    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = floor;
    const std::array<LinkedViewScratchNeeds, 4> views{ needs, needs, needs, needs };
    PlannedFrame frame{ kMainRenderView, kMainRenderView, kMainRenderView, kMainRenderView };
    frame.Decide(room, { .Essential = needs.Essential }, views);
    for (std::size_t view = 0; view < 3; ++view)
        EXPECT_EQ(frame.AdmissionOf(view), LinkedViewAdmission::Whole) << view;
    EXPECT_EQ(frame.AdmissionOf(3), LinkedViewAdmission::Dropped);
}

// Decals are what gives way: a view's own, and then the main view's.
TEST(LinkedViewScratch, DecalsPastTheSliceCostNoView)
{
    constexpr std::uint64_t uniformAlignment = 256;
    const RenderViewFrame empty;
    RenderViewFrame decals;
    for (int index = 0; index < 8; ++index)
        decals.Queue.Add(ItemOfPass(ShaderPassId::ForwardDecal));
    const LinkedViewScratchNeeds without = ScratchNeedsOf(empty, 0, uniformAlignment);
    const LinkedViewScratchNeeds with = ScratchNeedsOf(decals, 0, uniformAlignment);
    EXPECT_EQ(with.Essential, without.Essential) << "decals draw with their surfaces' constants";
    const std::uint64_t decalBytes = with.Optional[static_cast<std::size_t>(ScratchPool::Optional)];
    ASSERT_GT(decalBytes, 0u);

    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::MainView)] = EngineGraphicsConfig{}.ScratchViewFloorBytes;
    const std::array<LinkedViewScratchNeeds, 3> views{ with, with, with };
    PlannedFrame frame{ kMainRenderView, kMainRenderView, kMainRenderView };
    const auto expectAdmitted = [&](std::uint64_t sharedLeft, const LinkedViewScratchNeeds& main, std::size_t whole) {
        room.SharedLeft = sharedLeft;
        frame.Decide(room, main, views);
        for (std::size_t view = 0; view < views.size(); ++view)
            EXPECT_EQ(frame.AdmissionOf(view),
                      view < whole ? LinkedViewAdmission::Whole : LinkedViewAdmission::WithoutOptional)
                << view << " with " << sharedLeft << " shared bytes";
    };
    expectAdmitted(4 * decalBytes, with, 3);
    expectAdmitted(4 * decalBytes - 1, with, 2);
    expectAdmitted(2 * decalBytes, with, 1);
    expectAdmitted(decalBytes, without, 1);
    expectAdmitted(0, with, 0);
}

// A linked view mirrors nothing on screen, so it reserves nothing for it.
TEST(LinkedViewScratch, TheMainViewReservesWhatItMirrorsAsOptional)
{
    constexpr std::uint64_t uniformAlignment = 256;
    RenderViewFrame view;
    view.Queue.Add(ItemOfPass(ShaderPassId::ForwardTransparent));
    const LinkedViewScratchNeeds linked = ScratchNeedsOf(view, 0, uniformAlignment);
    view.MirrorsSceneOnScreen = true;
    const LinkedViewScratchNeeds main = ScratchNeedsOf(view, 0, uniformAlignment);
    EXPECT_EQ(main.Essential, linked.Essential);
    EXPECT_EQ(main.Optional, CombinedNeed(linked.Optional, MirroredScratchNeed(1, uniformAlignment)));
}

TEST(LinkedViewScratch, TheMainViewReservesItsPolishedItemsAsOptional)
{
    constexpr std::uint64_t uniformAlignment = 256;
    RenderViewFrame view;
    RenderQueueItem polished = ItemOfPass(ShaderPassId::ForwardOpaque);
    polished.MayBePolished = true;
    view.Queue.Add(polished);
    view.Queue.Add(ItemOfPass(ShaderPassId::ForwardOpaque));
    const LinkedViewScratchNeeds linked = ScratchNeedsOf(view, 0, uniformAlignment);
    view.PolishedMirrorsSceneOnScreen = true;
    EXPECT_EQ(ScratchNeedsOf(view, 0, uniformAlignment).Optional, linked.Optional) << "no room has a picture";
    view.Lights.NeedsReflectionPipelines = true;
    const LinkedViewScratchNeeds main = ScratchNeedsOf(view, 0, uniformAlignment);
    EXPECT_EQ(main.Essential, linked.Essential);
    EXPECT_EQ(main.Optional, CombinedNeed(linked.Optional, MirroredScratchNeed(1, uniformAlignment)));
}

// The surfaces that read what is mirrored are drawn after it, and must not lose their own scratch to it.
TEST(MirroredFits, OnlyWhereTheBlendedItemsKeepTheirRoom)
{
    constexpr std::uint64_t uniformAlignment = 256;
    constexpr std::uint32_t items = 3;
    const ScratchNeed blended = BlendedScratchNeed(items, uniformAlignment);
    const ScratchNeed both = CombinedNeed(blended, MirroredScratchNeed(items, uniformAlignment));
    const std::uint64_t bytes = std::accumulate(both.begin(), both.end(), std::uint64_t{ 0 });
    EXPECT_FALSE(MirroredFits({ .SharedLeft = bytes - 1 }, blended, items, uniformAlignment));

    FrameScratchRing ring(1, bytes);
    ring.BeginFrame();
    ASSERT_TRUE(MirroredFits(ring.Room(), blended, items, uniformAlignment));
    for (int draw = 0; draw < 2; ++draw)
    {
        EXPECT_TRUE(ring.Allocate(sizeof(MeshViewUniforms), uniformAlignment).IsValid());
        EXPECT_EQ(ring.AllocateElements(items, sizeof(MeshInstanceData), GpuFrameScratch::kVertexAlignment).Bytes,
                  items * sizeof(MeshInstanceData));
    }
}

// The ring pads a uniform block up to its alignment from wherever the streams
// before it ended, and charges the padding to the block's pool: a need that
// leaves it out admits a view the main view's block then cannot follow.
TEST(LinkedViewScratch, ASliceWithinTheUniformPaddingOfFullStillLeavesTheMainViewItsBlock)
{
    constexpr std::uint64_t uniformAlignment = 256;
    constexpr std::uint64_t streamBytes = GpuFrameScratch::kVertexAlignment;
    constexpr std::uint64_t padding = uniformAlignment - GpuFrameScratch::kVertexAlignment;
    const RenderViewFrame empty;
    const LinkedViewScratchNeeds needs = ScratchNeedsOf(empty, 0, uniformAlignment);
    const std::size_t mainViewPool = static_cast<std::size_t>(ScratchPool::MainView);
    const std::uint64_t block = needs.Essential[mainViewPool] - padding;
    ASSERT_EQ(block % uniformAlignment, 0u);

    struct Case
    {
        std::uint64_t Slice;
        LinkedViewAdmission Admission;
    };
    const std::uint64_t padded = streamBytes + 2 * (block + padding);
    for (const Case& slice : { Case{ padded - 1, LinkedViewAdmission::Dropped },
                               Case{ padded, LinkedViewAdmission::Whole },
                               Case{ uniformAlignment + 2 * block - streamBytes, LinkedViewAdmission::Dropped } })
    {
        FrameScratchRing ring(1, slice.Slice);
        ring.BeginFrame();
        ASSERT_TRUE(ring.Allocate(streamBytes, GpuFrameScratch::kVertexAlignment).IsValid());
        PlannedFrame frame{ kMainRenderView };
        frame.Decide(ring.Room(), needs, std::array<LinkedViewScratchNeeds, 1>{ needs });
        EXPECT_EQ(frame.AdmissionOf(0), slice.Admission) << "slice " << slice.Slice;
        if (frame.AdmissionOf(0) != LinkedViewAdmission::Dropped)
        {
            EXPECT_TRUE(ring.Allocate(block, uniformAlignment, ScratchPool::MainView).IsValid());
        }
        EXPECT_TRUE(ring.Allocate(block, uniformAlignment, ScratchPool::MainView).IsValid())
            << "the main view starved at slice " << slice.Slice;
    }
}

// A view whose target cannot be made draws nothing and holds no scratch, so a view
// after it that fits beside the main view still draws whole.
TEST(LinkedViewScratch, AViewWithoutATargetReservesNoScratchForItselfOrTheViewsInsideIt)
{
    ScratchRoom room;
    room.FloorLeft[static_cast<std::size_t>(ScratchPool::World)] = 2000;
    room.SharedLeft = 0;
    const std::array<LinkedViewScratchNeeds, 3> views{ {
        { .Essential = Need(0, 1000, 0) },
        // Inside the first: it would fit beside it, but the first has no image to show it on.
        { .Essential = Need(0, 1000, 0) },
        // Fits only if neither of the first two holds any room.
        { .Essential = Need(0, 1500, 0) },
    } };
    PlannedFrame frame{ kMainRenderView, 1, kMainRenderView };
    frame.TargetFails = { 0 };
    frame.Decide(room, {}, views);
    EXPECT_EQ(frame.Frame.Views()[0].Outcome, LinkedViewOutcome::NoTarget);
    EXPECT_EQ(frame.Frame.Views()[1].Outcome, LinkedViewOutcome::ParentNotDrawn);
    EXPECT_EQ(frame.Frame.Views()[2].Outcome, LinkedViewOutcome::Drawn) << "the room the first two would have held";
    EXPECT_EQ(frame.AdmissionOf(2), LinkedViewAdmission::Whole);
    EXPECT_EQ(frame.Acquired, (std::vector<std::size_t>{ 0, 2 }));
}

// What the plan decides and declares for a frame's chosen views, with scratch to spare:
// each row names the record every view is seen in, the slots whose target fails, each
// view's outcome, and the slots in the order the composition records them.
TEST(LinkedViewDrawPlan, ViewsRecordAfterTheViewsSeenInThemAndOnlyInsideAViewThatDraws)
{
    using enum LinkedViewOutcome;
    struct Row
    {
        const char* Name;
        std::vector<std::size_t> Parents;
        std::vector<std::size_t> TargetFails;
        std::vector<LinkedViewOutcome> Outcomes;
        std::vector<std::size_t> Order;
    };
    const Row rows[] = {
        { "a chain records deepest first", { 0, 1, 2 }, {}, { Drawn, Drawn, Drawn }, { 2, 1, 0 } },
        { "two views inside one record before it", { 0, 1, 1, 0 }, {}, { Drawn, Drawn, Drawn, Drawn }, { 3, 2, 1, 0 } },
        { "beside each other, in reverse", { 0, 0, 0 }, {}, { Drawn, Drawn, Drawn }, { 2, 1, 0 } },
        { "a first level without a target takes its chain flat", { 0, 1, 2 }, { 0 },
          { NoTarget, ParentNotDrawn, ParentNotDrawn }, {} },
        { "a middle level without a target leaves the first drawn", { 0, 1, 2 }, { 1 },
          { Drawn, NoTarget, ParentNotDrawn }, { 0 } },
        { "a view seen whole inside one without a target", { 0, 1, 0 }, { 0 },
          { NoTarget, ParentNotDrawn, Drawn }, { 2 } },
        { "a deepest level without a target", { 0, 1, 2 }, { 2 }, { Drawn, Drawn, NoTarget }, { 1, 0 } },
        { "a chain and a branch", { 0, 1, 1, 2 }, {}, { Drawn, Drawn, Drawn, Drawn }, { 3, 2, 1, 0 } },
        { "a branch without a target leaves its sibling", { 0, 1, 1, 2 }, { 1 },
          { Drawn, NoTarget, Drawn, ParentNotDrawn }, { 2, 0 } },
    };
    for (const Row& row : rows)
    {
        SCOPED_TRACE(row.Name);
        PlannedFrame frame(row.Parents);
        frame.TargetFails = row.TargetFails;
        frame.Decide(Unlimited(), {}, NoNeeds());
        std::vector<LinkedViewOutcome> outcomes;
        for (const LinkedView& view : frame.Frame.Views())
            outcomes.push_back(view.Outcome);
        EXPECT_EQ(outcomes, row.Outcomes);

        frame.Record();
        EXPECT_EQ(frame.Ran, row.Order);
        EXPECT_TRUE(frame.Composition.Diagnostics().empty()) << "no view waits on one that was not declared";
        for (const LinkedView& view : frame.Frame.Views())
        {
            const bool drawn = view.Outcome == Drawn;
            EXPECT_EQ(view.TargetBindless, drawn ? 100 + view.Record - 1 : kNoLinkedViewTarget);
            EXPECT_EQ(frame.Plan.AdmissionOf(view), drawn ? LinkedViewAdmission::Whole : LinkedViewAdmission::Dropped);
        }
    }
}
