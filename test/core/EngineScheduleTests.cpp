#include <gtest/gtest.h>

#include <app/EngineSchedule.h>

#include <algorithm>
#include <core/config/EngineConfig.h>
#include <ecs/WorldComponentSchema.h>
#include <input/InputFrame.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeWorld.h>

namespace
{
std::vector<std::string> CallLog;

WorldComponentSchema EmptySchema()
{
    WorldComponentSchema schema;
    schema.Seal();
    return schema;
}

struct ScheduleHarness
{
    ScheduleHarness()
        : Schema(EmptySchema())
        , RuntimeWorldState(Schema)
    {
    }

    const FrameZoneView& BuildView()
    {
        (void)RuntimeWorldState.BeginResidencyProcessing();
        RuntimeWorldState.FinalizeResidencyProcessing();
        return RuntimeWorldState.BuildFrameView();
    }

    void EndView()
    {
        RuntimeWorldState.EndFrameView();
    }

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    InputFrame Input;
    WorldComponentSchema Schema;
    RuntimeWorld RuntimeWorldState;
    EngineSchedule Schedule;
};

struct FixedA
{
    void Init() { CallLog.push_back("A::Init"); }
    void FixedLogic(FixedLogicContext&)
    {
        CallLog.push_back("A::FixedLogic");
    }
    void Shutdown() { CallLog.push_back("A::Shutdown"); }
};

struct FixedB
{
    void Init() { CallLog.push_back("B::Init"); }
    void FixedLogic(FixedLogicContext&)
    {
        CallLog.push_back("B::FixedLogic");
    }
    void Shutdown() { CallLog.push_back("B::Shutdown"); }
};

struct FixedC
{
    void FixedLogic(FixedLogicContext&)
    {
        CallLog.push_back("C::FixedLogic");
    }
};

struct MultiPhase
{
    int PreSimulateCount = 0;
    int FixedCount = 0;
    int FrameCount = 0;
    int ExtractCount = 0;

    void PreSimulate(PreSimulateContext&) { ++PreSimulateCount; }
    void FixedLogic(FixedLogicContext&) { ++FixedCount; }
    void FrameUpdate(FrameUpdateContext&) { ++FrameCount; }
    void ExtractRender(RenderExtractContext&) { ++ExtractCount; }
};

class EngineScheduleTest : public ::testing::Test
{
protected:
    void SetUp() override { CallLog.clear(); }
};
} // namespace

TEST_F(EngineScheduleTest, RegisterAndGet)
{
    EngineSchedule schedule;
    schedule.Register<FixedA>();

    EXPECT_NE(schedule.Get<FixedA>(), nullptr);
    EXPECT_TRUE(schedule.Has<FixedA>());
    EXPECT_FALSE(schedule.Has<FixedB>());
}

TEST_F(EngineScheduleTest, InitAndShutdownUseRegistrationAndReverseOrder)
{
    EngineSchedule schedule;
    schedule.Register<FixedA>();
    schedule.Register<FixedB>();

    schedule.Init();
    EXPECT_EQ(
        CallLog,
        (std::vector<std::string>{ "A::Init", "B::Init" }));

    CallLog.clear();
    schedule.Shutdown();
    EXPECT_EQ(
        CallLog,
        (std::vector<std::string>{
            "B::Shutdown",
            "A::Shutdown",
        }));
}

TEST_F(EngineScheduleTest, DependencyOrderingAppliesWithinPhase)
{
    ScheduleHarness harness;
    harness.RuntimeWorldState.AttachZone(
        ZoneId{ 1 },
        ZoneParticipation{ .Logic = true });
    harness.Schedule.Register<FixedC>();
    harness.Schedule.Register<FixedB>();
    harness.Schedule.Register<FixedA>();
    harness.Schedule.After<FixedB, FixedA>();
    harness.Schedule.After<FixedC, FixedB>();
    harness.Schedule.Init();

    const FrameZoneView& view = harness.BuildView();
    FixedLogicContext context{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Time = {},
        .Entities = *view.Entities,
        .Partitions = view.Logic,
    };
    harness.Schedule.RunFixedLogic(context);
    harness.EndView();

    EXPECT_EQ(
        CallLog,
        (std::vector<std::string>{
            "B::Init",
            "A::Init",
            "A::FixedLogic",
            "B::FixedLogic",
            "C::FixedLogic",
        }));
}

TEST_F(EngineScheduleTest, DispatchesOnlyImplementedPhases)
{
    ScheduleHarness harness;
    harness.RuntimeWorldState.AttachZone(
        ZoneId{ 1 },
        ZoneParticipation{ .Visible = true, .Logic = true });
    MultiPhase& system = harness.Schedule.Register<MultiPhase>();
    harness.Schedule.Init();

    const FrameZoneView& view = harness.BuildView();
    PreSimulateContext preSimulate{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Input = harness.Input,
        .Entities = *view.Entities,
        .Partitions = view.Logic,
    };
    harness.Schedule.RunPreSimulate(preSimulate);

    FixedLogicContext fixed{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Time = {},
        .Entities = *view.Entities,
        .Partitions = view.Logic,
    };
    harness.Schedule.RunFixedLogic(fixed);

    FrameUpdateContext frame{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Input = harness.Input,
        .WallDeltaSeconds = 0.016,
        .Presentation = {},
        .Entities = *view.Entities,
        .Partitions = view.Logic,
    };
    harness.Schedule.RunFrameUpdate(frame);

    RenderExtractContext extract{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Presentation = {},
        .Entities = *view.Entities,
        .Partitions = view.Visible,
    };
    harness.Schedule.RunExtractRender(extract);
    harness.EndView();

    EXPECT_EQ(system.PreSimulateCount, 1);
    EXPECT_EQ(system.FixedCount, 1);
    EXPECT_EQ(system.FrameCount, 1);
    EXPECT_EQ(system.ExtractCount, 1);
}

TEST_F(EngineScheduleTest, RuntimeWorldBuildsDomainPartitionView)
{
    ScheduleHarness harness;
    RuntimeZoneRecord& logic = harness.RuntimeWorldState.AttachZone(
        ZoneId{ 1 },
        ZoneParticipation{ .Logic = true });
    RuntimeZoneRecord& physics = harness.RuntimeWorldState.AttachZone(
        ZoneId{ 2 },
        ZoneParticipation{ .Visible = true, .Physics = true });

    const FrameZoneView& view = harness.BuildView();

    EXPECT_EQ(view.Entities, &harness.RuntimeWorldState.Entities());
    EXPECT_TRUE(view.Logic.Contains(PersistentStoragePartition));
    EXPECT_TRUE(view.Physics.Contains(PersistentStoragePartition));
    EXPECT_TRUE(view.Visible.Contains(PersistentStoragePartition));
    EXPECT_TRUE(view.Logic.Contains(logic.Partition));
    EXPECT_FALSE(view.Visible.Contains(logic.Partition));
    EXPECT_TRUE(view.Physics.Contains(physics.Partition));
    EXPECT_TRUE(view.Visible.Contains(physics.Partition));
    EXPECT_FALSE(view.Logic.Contains(physics.Partition));

    harness.EndView();
}

//=============================================================================
// Ordering that does not exist
//
// A dependency is recorded per phase list, against an entry that has to be
// there to receive it. Both ways of missing were silent, and a scheduling
// fault that is silent is the one nobody finds: it does not crash, it reorders
// two systems by however their registration happened to fall, and the symptom
// turns up somewhere else entirely.
//=============================================================================

namespace
{
    // Registered nowhere, so an edge naming it has nothing to attach to.
    struct NeverRegistered
    {
        void FixedLogic(FixedLogicContext&) {}
    };

    // A different phase from FixedA, so the two share no list.
    struct FrameOnly
    {
        void FrameUpdate(FrameUpdateContext&) {}
    };
}

TEST(EngineScheduleOrderingDeath, AnEdgeNamingAnUnregisteredSystemDies)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ScheduleHarness harness;
    harness.Schedule.Register<FixedA>();

    EXPECT_DEATH((harness.Schedule.After<FixedA, NeverRegistered>()),
                 "not registered");
}

TEST(EngineScheduleOrderingDeath, AnEdgeOnAnUnregisteredSubjectDies)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ScheduleHarness harness;
    harness.Schedule.Register<FixedA>();

    EXPECT_DEATH((harness.Schedule.After<NeverRegistered, FixedA>()),
                 "not registered");
}

// Both are registered and there is still no ordering to record, because a
// dependency lives in the phase list the two share and they share none.
TEST(EngineScheduleOrderingDeath, AnEdgeBetweenSystemsSharingNoPhaseDies)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ScheduleHarness harness;
    harness.Schedule.Register<FixedA>();
    harness.Schedule.Register<FrameOnly>();

    EXPECT_DEATH((harness.Schedule.After<FrameOnly, FixedA>()),
                 "share no frame phase");
}

TEST(EngineScheduleOrderingDeath, ACycleDiesAtInitInsteadOfDroppingSystems)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ScheduleHarness harness;
    harness.Schedule.Register<FixedA>();
    harness.Schedule.Register<FixedB>();
    harness.Schedule.After<FixedA, FixedB>();
    harness.Schedule.After<FixedB, FixedA>();

    EXPECT_DEATH(harness.Schedule.Init(), "cycle");
}

TEST(EngineScheduleOrdering, AnEdgeWithinOnePhaseIsRecorded)
{
    ScheduleHarness harness;
    harness.Schedule.Register<FixedA>();
    harness.Schedule.Register<FixedB>();
    harness.Schedule.After<FixedB, FixedA>();
    harness.Schedule.Init();

    CallLog.clear();
    const FrameZoneView& view = harness.BuildView();
    FixedLogicContext ctx{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Time = {},
        .Entities = *view.Entities,
        .Partitions = view.Logic,
    };
    harness.Schedule.RunFixedLogic(ctx);
    harness.EndView();

    const auto a = std::find(CallLog.begin(), CallLog.end(), "A::FixedLogic");
    const auto b = std::find(CallLog.begin(), CallLog.end(), "B::FixedLogic");
    ASSERT_NE(a, CallLog.end());
    ASSERT_NE(b, CallLog.end());
    EXPECT_LT(a, b);
}

namespace
{
    struct TimedSystem
    {
        int Runs = 0;
        void FixedLogic(FixedLogicContext&) { ++Runs; }
    };

    std::uint64_t TimedCalls(const EngineSchedule& schedule)
    {
        std::uint64_t calls = 0;
        for (const ScheduleSystemTiming& timing : schedule.CollectTimings())
            calls += timing.Calls;
        return calls;
    }
}

TEST(EngineScheduleTiming, CountsOnlyWhileEnabledAndResets)
{
    ScheduleHarness harness;
    TimedSystem& system = harness.Schedule.Register<TimedSystem>();
    harness.Schedule.Init();
    const FrameZoneView& view = harness.BuildView();
    FixedLogicContext ctx{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Time = {},
        .Entities = *view.Entities,
        .Partitions = view.Logic,
    };

    harness.Schedule.RunFixedLogic(ctx);
    EXPECT_EQ(TimedCalls(harness.Schedule), 0u);

    harness.Schedule.SetTimingEnabled(true);
    harness.Schedule.RunFixedLogic(ctx);
    harness.Schedule.RunFixedLogic(ctx);
    EXPECT_EQ(TimedCalls(harness.Schedule), 2u);
    ASSERT_EQ(harness.Schedule.CollectTimings().size(), 1u);
    EXPECT_STREQ(harness.Schedule.CollectTimings()[0].Phase, "FixedLogic");

    harness.Schedule.ResetTimings();
    EXPECT_EQ(TimedCalls(harness.Schedule), 0u);
    EXPECT_EQ(system.Runs, 3);
    harness.EndView();
}

// A system's own Order, beside the edges a game declares outside it.

namespace
{
    struct SelfOrderedFirst
    {
        static void Order(SystemOrder& order)
        {
            order.Before<FixedA>();
            order.BeforeIfPresent<NeverRegistered>();
            order.AfterIfPresent<NeverRegistered>();
        }
        void FixedLogic(FixedLogicContext&) { CallLog.push_back("First::FixedLogic"); }
        void Close() { CallLog.push_back("First::Close"); }
    };

    struct SelfOrderedLast
    {
        static void Order(SystemOrder& order) { order.After<SelfOrderedFirst, FixedA>(); }
        void FixedLogic(FixedLogicContext&) { CallLog.push_back("Last::FixedLogic"); }
        void Close() { CallLog.push_back("Last::Close"); }
    };

    struct OrderedAfterNothing
    {
        static void Order(SystemOrder& order) { order.After<NeverRegistered>(); }
        void FixedLogic(FixedLogicContext&) {}
    };
}

TEST(EngineScheduleOrdering, ASystemsOwnOrderHoldsWhateverTheRegistrationOrder)
{
    ScheduleHarness harness;
    harness.Schedule.Register<SelfOrderedLast>();
    harness.Schedule.Register<FixedA>();
    harness.Schedule.Register<SelfOrderedFirst>();
    harness.Schedule.Init();

    CallLog.clear();
    const FrameZoneView& view = harness.BuildView();
    FixedLogicContext ctx{
        .Config = harness.Config,
        .Runtime = harness.Runtime,
        .Time = {},
        .Entities = *view.Entities,
        .Partitions = view.Logic,
    };
    harness.Schedule.RunFixedLogic(ctx);
    harness.EndView();

    EXPECT_EQ(CallLog, (std::vector<std::string>{ "First::FixedLogic", "A::FixedLogic", "Last::FixedLogic" }));
}

TEST(EngineScheduleOrderingDeath, ASystemOrderedAfterAnUnregisteredOneDiesNamingBoth)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ScheduleHarness harness;
    harness.Schedule.Register<OrderedAfterNothing>();

    EXPECT_DEATH(harness.Schedule.Init(), "OrderedAfterNothing.*after.*NeverRegistered.*not registered");
}

TEST(EngineSchedule, CloseReachesTheLastRegisteredFirstAndLeavesSystemsAlive)
{
    ScheduleHarness harness;
    harness.Schedule.Register<SelfOrderedFirst>();
    harness.Schedule.Register<FixedA>();
    harness.Schedule.Register<SelfOrderedLast>();
    harness.Schedule.Init();

    CallLog.clear();
    harness.Schedule.Close();

    EXPECT_EQ(CallLog, (std::vector<std::string>{ "Last::Close", "First::Close" }));
    EXPECT_TRUE(harness.Schedule.Has<SelfOrderedFirst>());
}
