#pragma once

#include "LogicGraphWorld.h"

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <logic/EntitySlots.h>
#include <logic/graph/LogicGraph.h>
#include <logic/graph/LogicGraphSystem.h>
#include <logic/steps/LogicSignal.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>

#include <cstdint>
#include <format>
#include <initializer_list>
#include <utility>

// Answers test.task, a lease that can complete, and test.lamp, one that goes on until it is let go.
class TestHolds
{
public:
    struct Taken
    {
        LeaseOwner Owner;
        EntityId Target{};
        double Amount = 0.0;
        LeaseStanding Stands = LeaseStanding::Held;
    };

    // What is held now, in the order it was taken.
    std::vector<Taken> Held;
    std::size_t TimesTaken = 0;
    std::size_t TimesLetGo = 0;
    VerbAnswer Answer;
    LeaseStanding TakenAs = LeaseStanding::Held;
    // Whether one entity can be held by one holder at a time.
    bool OnePlace = false;

    VerbAnswer Invoke(const VerbInvocation& invocation)
    {
        const auto held = std::ranges::find(Held, invocation.Owner, &Taken::Owner);
        switch (invocation.Step)
        {
        case LeaseStep::Probe:
            return VerbAnswerOf(held != Held.end() ? held->Stands : LeaseStanding::Failed);
        case LeaseStep::Release:
            TimesLetGo += held != Held.end() ? 1 : 0;
            if (held != Held.end())
                Held.erase(held);
            return {};
        case LeaseStep::Acquire: break;
        case LeaseStep::Update:
        case LeaseStep::None: return VerbAdmission::Refused;
        }
        Taken taken{ .Owner = invocation.Owner, .Target = {}, .Amount = 0.0, .Stands = TakenAs };
        (void)invocation.Arguments->TryGetEntity(0, taken.Target);
        (void)invocation.Arguments->TryGetFloat(1, taken.Amount);
        if (OnePlace && std::ranges::find(Held, taken.Target, &Taken::Target) != Held.end())
            return VerbAdmission::Refused;
        if (!Answer.Accepted())
            return Answer;
        ++TimesTaken;
        (held != Held.end() ? *held : Held.emplace_back()) = taken;
        return {};
    }

    [[nodiscard]] std::vector<EntityId> Targets() const
    {
        std::vector<EntityId> targets;
        for (const Taken& taken : Held)
            targets.push_back(taken.Target);
        return targets;
    }

    // Of what is held, and of whatever is taken from now on.
    void SetAll(LeaseStanding stands)
    {
        for (Taken& taken : Held)
            taken.Stands = stands;
        TakenAs = stands;
    }
};

// A LogicGraphWorld whose graphs run, a tick of a tenth of a second at a time.
class RunningLogicGraphs : public LogicGraphWorld
{
public:
    static constexpr double kTick = 0.1;

    // A `host` knows its components already.
    explicit RunningLogicGraphs(World* host = nullptr)
        : LogicGraphWorld(host)
    {
        if (host == nullptr)
        {
            ComponentRegistrar registrar(Entities);
            registrar.Add<LogicGraph>();
            registrar.Add<EntitySlots>();
            registrar.Add<PersistentIdComponent>();
            registrar.Add<GameplayTagContainer>();
        }
        Verbs->SetEntityIndex(&Entities.EnsureResource<PersistentEntityIndex>());
        DeclareHolds();
        System = &RegisterLogicGraphSystem(Schedule, Entities,
                                           { .Clock = Clock, .Verbs = *Verbs, .Events = *Events, .Queries = &*Queries,
                                             .DataAssets = &Data },
                                           Console, Logging);
        System->SetLogRefusals(true);
        Schedule.Init();
        Awake.Add(StoragePartitionId::Default());
        RunFixedLogic();
    }

    ~RunningLogicGraphs() { Schedule.Shutdown(); }

    // The zone everything is placed in stops running logic, and runs it again.
    void Sleep()
    {
        Awake = {};
        TellOfLogic({});
    }
    void Wake()
    {
        Awake.Add(StoragePartitionId::Default());
        TellOfLogic({ .Logic = true });
    }

    EntityId Named(std::uint64_t identity)
    {
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ PersistentEntityId{ identity } });
        return entity;
    }

    // Loads `graph`, and puts it on an entity of its own.
    EntityId Place(std::string_view graph, std::initializer_list<EntitySlot> slots = {}, std::uint64_t identity = 0)
    {
        const std::string path = std::format("asset://graphs/placed_{}.sdata", ++Loaded);
        EXPECT_EQ(Load(path, graph), "") << graph;
        return PlaceLoaded(path, slots, identity);
    }

    EntityId PlaceLoaded(std::string_view path, std::initializer_list<EntitySlot> slots = {},
                         std::uint64_t identity = 0, std::span<const AuthoredParameterValue> settings = {})
    {
        const EntityId entity = identity != 0 ? Named(identity) : Entities.CreateEntity();
        if (slots.size() > 0)
            SetEntitySlots(Entities, entity, std::span(slots.begin(), slots.size()));
        LogicGraph graph{ .Graph = Data.Find(path) };
        if (!settings.empty())
            graph.Settings = LogicGraphPlacementsOf(Entities).Settings.Make(settings);
        Entities.AddComponent<LogicGraph>(entity, graph);
        return entity;
    }

    void Tick(int count = 1)
    {
        for (int i = 0; i < count; ++i)
        {
            Clock.EndFixedTick();
            RunFixedLogic();
        }
    }

    std::uint32_t Signal(EntityId entity, std::string_view tag = "Test.Red", EntityId instigator = {})
    {
        return Events->Announce(entity, LogicSignalled{ .Signal = Tags.FindTag(tag), .Instigator = instigator }).Admitted;
    }

    // The key of the state the graph on `entity` is in, or how it is in none.
    [[nodiscard]] std::string StateOf(EntityId entity) const
    {
        const LogicGraphRun* run = System->RunOf(entity);
        if (run == nullptr || !run->IsStarted())
            return "none";
        return run->HasEnded() ? "ended" : run->StateOf(run->Parts.front()).Key;
    }

    // What the graph on `entity` did, one line each, oldest first.
    [[nodiscard]] std::vector<std::string> DidOn(EntityId entity) const
    {
        std::vector<std::string> lines;
        System->History().ForEach([&](const LogicGraphRecord& record) {
            if (record.Self == entity)
                lines.push_back(DescribeLogicGraphRecord(record, Verbs->Registry()));
        });
        return lines;
    }

    [[nodiscard]] std::vector<double> Amounts() const
    {
        std::vector<double> amounts;
        for (const TestOpened& opened : Doors.Opened)
            amounts.push_back(opened.Amount);
        return amounts;
    }

    FixedSimulationLoop Clock{ kTick };
    ConsoleRegistry Console;
    EngineConfig Config;
    RuntimeFrameLoop Frames;
    StoragePartitionSet Awake;
    EngineSchedule Schedule;
    LogicGraphSystem* System = nullptr;
    TestHolds Tasks;
    TestHolds Lamps;

private:
    // Between two calls of Tick it is still the tick that ran last, after its graphs.
    void RunFixedLogic()
    {
        const FixedSimTime now{ .DeltaSeconds = kTick, .TickIndex = Clock.GetTickIndex() };
        Verbs->ReleaseAbandoned(Entities, now.TickIndex);
        FixedLogicContext fixed{
            .Config = Config, .Runtime = Frames, .Time = now, .Entities = Entities, .Partitions = Awake
        };
        Schedule.RunFixedLogic(fixed);
    }

    void TellOfLogic(ZoneParticipation now)
    {
        ZoneResidencyChange change;
        change.Kind = ZoneResidencyChangeKind::ParticipationChanged;
        change.Partition = StoragePartitionId::Default();
        change.Current = now;
        ZoneResidencyContext residency{ .Config = Config, .Entities = Entities, .Changes = { &change, 1 } };
        Schedule.RunZoneResidency(residency);
    }

    void DeclareHolds()
    {
        VerbRegistrationScope verbs(*FindVerbRegistry(Entities), "test.holds");
        for (const char* name : { "test.task", "test.lamp" })
        {
            VerbDefinition hold;
            hold.Name = name;
            hold.Kind = VerbKind::Lease;
            hold.Completes = hold.Name == "test.task";
            hold.HeldOn = 0;
            hold.Arguments.Children = { MakeDataField(DataFieldKind::Entity, "target", "Target"),
                                        MakeOptionalDataField(DataFieldKind::Float, "amount", "Amount") };
            (void)verbs.Declare(std::move(hold));
        }
        EXPECT_TRUE(verbs.Commit());
        HoldTokens.push_back(Verbs->Bind(Verbs->Registry().Find("test.task"), Tasks));
        HoldTokens.push_back(Verbs->Bind(Verbs->Registry().Find("test.lamp"), Lamps));
    }

    std::vector<VerbBindingToken> HoldTokens;
    int Loaded = 0;
};

inline EntitySlot SlotGiven(std::string key, std::initializer_list<EntityId> entities)
{
    EntitySlot slot{ .Key = std::move(key), .Entities = {} };
    for (const EntityId entity : entities)
        slot.Entities.push_back({ .Entity = entity, .Target = {} });
    return slot;
}

inline EntitySlot SlotNamed(std::string key, std::initializer_list<std::uint64_t> identities)
{
    EntitySlot slot{ .Key = std::move(key), .Entities = {} };
    for (const std::uint64_t identity : identities)
        slot.Entities.push_back({ .Entity = {}, .Target = PersistentEntityId{ identity } });
    return slot;
}
