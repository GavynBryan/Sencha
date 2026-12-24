// The pose the simulation reads is the same on every machine that asks for one, with a
// window or without, for any number of workers. What a window adds goes on a copy.

#include "AnimCrowdFixture.h"

#include <anim/AnimPosePool.h>
#include <anim/AnimPresentationRequests.h>
#include <anim/AnimationRegistration.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <jobs/JobSystem.h>
#include <runtime/RuntimeFrameLoop.h>

#include <gtest/gtest.h>

#include <memory>
#include <tuple>

// Simulation that reads a character's pose, as hit volumes on its bones would.
struct PoseReadingComponent
{
    int Unused = 0;
};
SENCHA_DECLARE_COMPONENT_TYPE(PoseReadingComponent, "test.pose_reading");

template <>
struct ComponentTraits<PoseReadingComponent>
{
    using DerivedComponents = std::tuple<AnimSimulatedPoseConsumer>;
};

namespace
{
    using Pose = std::vector<Transform3f>;

    enum class Consumer
    {
        Drawing,
        Simulation,
        Both,
    };

    // A crowd whose rig has a presentation layer between two the simulation plays, run by
    // the schedule a host registers.
    struct Host : AnimCrowd::Fixture
    {
        JobSystem Workers;
        EngineConfig Config;
        RuntimeFrameLoop Runtime;
        StoragePartitionSet Partitions;
        EngineSchedule Schedule;

        Host(bool draws, std::uint32_t workers, Consumer consumer, int characters)
            : Workers(workers)
        {
            Entities.RegisterComponent<PoseReadingComponent>();
            for (const char* tag : { "anim.layer.reaction", "anim.intent.flinch" })
                (void)Tags().RegisterTag(tag);
            (void)Load("asset://bench/requests.sdata", kAnimRequestSchemaType,
                       R"({ "intents": [ { "intent": "anim.intent.flinch", "params": [] } ] })");
            (void)Load("asset://bench/reactions.sdata", kAnimBehaviorSetType, R"({ "behaviors": [
                { "tag": "anim.intent.flinch", "kind": "one_shot", "blend": { "in": "crossfade", "in_ms": 100 } } ] })");
            (void)Load("asset://bench/reaction_slots.sdata", kAnimSlotMapType, R"({ "rows": [
                { "id": "flinch", "behavior": "anim.intent.flinch", "clip": "asset://bench/walk.sanim" } ] })");
            Rig = Load("asset://bench/presented_rig.sdata", kAnimRigType, R"({
                "skeleton": "asset://bench/crowd.sskel", "facts": "asset://bench/facts.sdata",
                "requests": "asset://bench/requests.sdata",
                "behaviors": [ "asset://bench/behaviors.sdata", "asset://bench/reactions.sdata" ],
                "slot_maps": [ "asset://bench/slots.sdata", "asset://bench/reaction_slots.sdata" ],
                "layers": [ { "name": "anim.layer.base", "selector": "asset://bench/selector.sdata", "idle": "Anim.Idle" },
                            { "name": "anim.layer.reaction", "presentation": true },
                            { "name": "anim.layer.upper", "selector": "asset://bench/selector.sdata", "idle": "Anim.Idle",
                              "mode": "additive", "weight": 0.5, "mask": [ { "joint": "j1" } ] } ] })");
            EXPECT_TRUE(Bound(Rig).Valid) << Describe(Bound(Rig));

            Partitions.Add(PersistentStoragePartition);
            RegisterAnimationSystems(Schedule, nullptr, AnimationHost{ .MachineDraws = draws, .Jobs = &Workers });
            Schedule.Init();
            for (int i = 0; i < characters; ++i)
            {
                Characters.push_back(Character(Rig));
                if (consumer != Consumer::Simulation)
                    Entities.AddComponent(Characters.back(), AnimDrawnPoseConsumer{});
                if (consumer != Consumer::Drawing)
                    Entities.AddComponent(Characters.back(), PoseReadingComponent{});
            }
        }

        // Every fifth character is presented a flinch now and then, where one can be.
        void Run(AnimTick tick)
        {
            Now = tick;
            for (std::size_t i = 0; i < Characters.size(); ++i)
            {
                Motion(Characters[i]).Speed = ((tick + i * 7) / 12) % 2 == 0 ? 0.0f : 1.0f;
                AnimPresentationRequests* presented = Entities.TryGet<AnimPresentationRequests>(Characters[i]);
                if (presented == nullptr || i % 5 != 0 || tick % 40 != 10)
                    continue;
                AnimRequestDesc desc;
                desc.Source = Characters[i];
                desc.Intent = Tag("anim.intent.flinch");
                desc.Lifetime = AnimRequestLifetime::Fixed;
                desc.FixedTicks = 20;
                EXPECT_TRUE(IssueAnimRequest(presented->Set, desc, tick, nullptr).Accepted());
            }
            const FixedSimTime time{ .DeltaSeconds = kTick, .TickIndex = tick };
            FixedLogicContext logic{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                     .Partitions = Partitions };
            Schedule.RunFixedLogic(logic);
            PostFixedContext post{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                   .Partitions = Partitions };
            Schedule.RunPostFixed(post);
        }

        const AnimPosePool::Slot* SlotOf(EntityId entity)
        {
            const AnimPoseState* state = std::as_const(Entities).TryGet<AnimPoseState>(entity);
            const AnimPosePool* pool = Entities.TryGetResource<AnimPosePool>();
            return state != nullptr && pool != nullptr ? pool->Find(state->Slot, entity) : nullptr;
        }
    };

    // Every character's simulated pose on every tick, and how many drawn poses differed from it.
    struct Recording
    {
        std::vector<Pose> Simulated;
        int DrawnApart = 0;
    };

    Recording Record(bool draws, std::uint32_t workers)
    {
        Host host(draws, workers, Consumer::Both, 40);
        Recording recording;
        for (AnimTick tick = 0; tick < 90; ++tick)
        {
            host.Run(tick);
            for (const EntityId entity : host.Characters)
            {
                const AnimPosePool::Slot* slot = host.SlotOf(entity);
                if (slot == nullptr)
                {
                    ADD_FAILURE() << "a character went unposed on tick " << tick;
                    return recording;
                }
                recording.Simulated.push_back(slot->Simulated.Current);
                recording.DrawnApart += slot->Drawn().Current != slot->Simulated.Current ? 1 : 0;
            }
        }
        return recording;
    }
}

TEST(AnimSimulatedPose, IsTheSameWithAWindowAndWithoutForAnyWorkerCount)
{
    const Recording windowless = Record(false, 0);
    ASSERT_EQ(windowless.Simulated.size(), 40u * 90u);
    EXPECT_NE(windowless.Simulated.front(), windowless.Simulated.back()) << "the crowd moves";
    EXPECT_EQ(windowless.DrawnApart, 0);
    for (const auto& [draws, workers] :
         { std::pair{ false, 7u }, std::pair{ true, 0u }, std::pair{ true, 7u } })
    {
        const Recording other = Record(draws, workers);
        ASSERT_EQ(other.Simulated.size(), windowless.Simulated.size());
        for (std::size_t i = 0; i < other.Simulated.size(); ++i)
            ASSERT_TRUE(other.Simulated[i] == windowless.Simulated[i])
                << "record " << i << (draws ? " with" : " without") << " a window, " << workers << " workers";
        if (draws)
        {
            EXPECT_GT(other.DrawnApart, 0) << "the window showed its flinches";
        }
    }
}

TEST(AnimSimulatedPose, AWindowlessMachinePosesOnlyWhatItsSimulationReads)
{
    Host drawn(false, 0, Consumer::Drawing, 1);
    Host read(false, 0, Consumer::Simulation, 1);
    for (AnimTick tick = 0; tick < 3; ++tick)
    {
        drawn.Run(tick);
        read.Run(tick);
    }
    EXPECT_EQ(drawn.SlotOf(drawn.Characters[0]), nullptr) << "nothing here would draw it";
    ASSERT_FALSE(drawn.Bound(drawn.Rig).DrivesGameplay);
    EXPECT_FALSE(drawn.Playing(drawn.Characters[0]).Behavior.IsValid()) << "nor plays a rig nothing reads";
    ASSERT_NE(read.SlotOf(read.Characters[0]), nullptr);
    EXPECT_TRUE(read.SlotOf(read.Characters[0])->Simulated.HasCurrent);
    EXPECT_EQ(read.Entities.TryGet<AnimPresentationRequests>(read.Characters[0]), nullptr);
}

// What nobody draws has no presentation layer added, window or not.
TEST(AnimSimulatedPose, APoseOnlyTheSimulationReadsGetsNoPresentationLayer)
{
    Host host(true, 0, Consumer::Simulation, 1);
    for (AnimTick tick = 0; tick < 20; ++tick)
        host.Run(tick);
    const AnimPosePool::Slot* slot = host.SlotOf(host.Characters[0]);
    ASSERT_NE(slot, nullptr);
    EXPECT_FALSE(slot->WithPresentation.HasCurrent);
}

// The simulation can start or stop reading a pose at any time.
TEST(AnimSimulatedPose, APoseFollowsItsReaderComingAndGoing)
{
    Host host(false, 0, Consumer::Drawing, 1);
    const EntityId entity = host.Characters[0];
    host.Run(0);
    host.Entities.AddComponent(entity, PoseReadingComponent{});
    host.Run(1);
    ASSERT_NE(host.SlotOf(entity), nullptr);
    host.Entities.RemoveComponent<PoseReadingComponent>(entity);
    host.Entities.RemoveComponent<AnimSimulatedPoseConsumer>(entity);
    host.Run(2);
    EXPECT_EQ(host.SlotOf(entity), nullptr);
    EXPECT_EQ(host.Entities.GetResource<AnimPosePool>().LiveCount(), 0u);
}
