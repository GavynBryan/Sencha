#include "RunningLogicGraphs.h"

#include "../support/MemoryContent.h"

#include <assets/data/DataAssetLoader.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonStringify.h>
#include <core/serialization/JsonArchive.h>
#include <logic/graph/LogicGraphProgress.h>
#include <logic/graph/LogicGraphSerializer.h>
#include <world/RuntimeComponentSchema.h>
#include <world/SimulationAuthority.h>
#include <world/build/EntityBuildPackage.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <functional>

// What a running graph keeps through a save, through its zone unloading, and through an edit.

namespace
{
constexpr std::uint64_t kGate = 0x10;
constexpr std::string_view kInner = "asset://graphs/inner.sdata";

// A graph and what happens around it. The same tick by tick, whichever World it is played in.
struct Play
{
    std::string_view Name;
    std::string Graph;
    // Once in its tick: what is announced.
    std::function<void(RunningLogicGraphs&, EntityId, int)> Happens;
    // What is so in that tick, in any World.
    std::function<void(RunningLogicGraphs&, int)> IsSo;
};

class Stage
{
public:
    explicit Stage(const Play& play, int ticksBefore = 0)
        : Shown(play)
    {
        World.Tick(ticksBefore);
        EXPECT_EQ(World.Load(kInner, R"({
            "parameters": [{"key": "amount", "default": 1}], "slots": [{"key": "target"}],
            "variables": [{"key": "n", "type": "number", "starts": {"param": "amount"}}],
            "states": [{"key": "one", "steps": [{"key": "enter", "on_enter": true, "next": "rest"}, {"key": "rest", "wait": 0.3, "next": "go"},
                    {"key": "go", "go_to": "two"}]},
                {"key": "two", "steps": [{"key": "begin", "on_enter": true, "next": "pause"}, {"key": "pause", "wait": 0.2, "next": "open"},
                {"key": "open", "verb": "test.open", "arguments": {"target": {"slot": "target"}, "amount": {"variable": "n"}}, "next": "end"},
                {"key": "end", "end": true}]}]})"), "") << Shown.Name;
        for (const std::uint64_t door : { 0x21, 0x22, 0x23 })
            (void)World.Named(door);
        Gate = World.Place(play.Graph, { SlotNamed("doors", { 0x21, 0x22, 0x23 }), SlotNamed("door", { 0x22 }) }, kGate);
    }

    void Happen(int tick)
    {
        if (Shown.Happens)
            Shown.Happens(World, Gate, tick);
    }

    // What `tick` did, and how it left things.
    std::string Run(int tick)
    {
        if (Shown.IsSo)
            Shown.IsSo(World, tick);
        World.Doors.Opened.clear();
        World.Tick();
        std::string did = std::format("{}: in {}, opened", tick, World.StateOf(Gate));
        for (const TestOpened& opened : World.Doors.Opened)
            did += std::format(" {}:{}", Identity(opened.Target), opened.Amount);
        std::vector<std::string> lit;
        for (const TestHolds::Taken& lamp : World.Lamps.Held)
            lit.push_back(std::format(" {}:{}", Identity(lamp.Target), lamp.Amount));
        std::ranges::sort(lit);
        did += ", lit";
        for (const std::string& lamp : lit)
            did += lamp;
        return did;
    }

    [[nodiscard]] std::string Save() const
    {
        const std::optional<JsonValue> saved = SavedLogicGraphProgress(World.Entities, Gate);
        return saved ? JsonStringify(*saved) : std::string();
    }

    void Restore(const std::string& saved)
    {
        if (!saved.empty())
        {
            EXPECT_TRUE(LoadLogicGraphProgress(World.Entities, Gate, *JsonParse(saved))) << Shown.Name << saved;
        }
    }

    RunningLogicGraphs World;
    EntityId Gate;

private:
    [[nodiscard]] std::uint64_t Identity(EntityId entity) const { return PersistableRefOf(World.Entities, entity).Target.Value; }

    const Play& Shown;
};

std::string Holding(std::string_view key, double amount, std::string_view more = {})
{
    return std::format(R"({{"key": "{}", "hold": "test.lamp", "arguments": {{"target": {{"slot": "door"}}, "amount": {}}}{}}})",
                       key, amount, more);
}

std::string Opening(std::string_view key, std::string_view amount, std::string_view more = {})
{
    return std::format(R"({{"key": "{}", "verb": "test.open", "arguments": {{"target": {{"slot": "door"}}, "amount": {}}}{}}})",
                       key, amount, more);
}

// Steps that go to `state` after a while.
std::string Later(double seconds, std::string_view state)
{
    return std::format(R"({{"key": "enter", "on_enter": true, "next": "rest"}}, {{"key": "rest", "wait": {}, "next": "go"}},
        {{"key": "go", "go_to": "{}"}})", seconds, state);
}

std::string Alone(std::string_view steps)
{
    return std::format(R"({{"slots": [{{"key": "door"}}, {{"key": "doors", "most": 8}}],
        "variables": [{{"key": "n", "type": "number", "starts": 1}}, {{"key": "who", "type": "entity"}}],
        "states": [{{"key": "only", "steps": [{{"key": "begin", "on_enter": true, "next": "first"}}, {}]}}]}})", steps);
}

void SignalNowAndThen(RunningLogicGraphs& world, EntityId gate, int tick)
{
    if (tick % 4 == 3)
        (void)world.Signal(gate, "Test.Red", gate);
    if (tick % 8 == 7)
        (void)world.Signal(gate, "Lift.Stop");
}

std::vector<Play> Plays()
{
    return {
        { "drawn waits and shuffled choices", Alone(
            R"({"key": "first", "wait": {"between": [0.1, 0.5]}, "next": "which"},
               {"key": "which", "choose": "shuffled", "options": [{"do": "a"}, {"do": "b"}, {"do": "c"}]}, )"
            + Opening("a", "1", R"(, "next": "turn")") + ", " + Opening("b", "2", R"(, "next": "turn")") + ", "
            + Opening("c", "3", R"(, "next": "turn")")
            + R"(, {"key": "turn", "choose": "in_order", "options": [{"do": "first"}, {"do": "say"}]}, )"
            + Opening("say", "9", R"(, "next": "first")")), {}, {} },
        { "each of a list in turn, with a hold", Alone(
            R"({"key": "first", "for_each": "doors", "as": "one", "in_turn": true, "do": "light", "next": "again"},
               {"key": "light", "hold": "test.lamp", "arguments": {"target": {"result": "one"}, "amount": 1}, "until": "open", "next": "pause"},
               {"key": "pause", "wait": 0.2, "next": "open"},
               {"key": "open", "verb": "test.open", "arguments": {"target": {"result": "one"}, "amount": 2}},
               {"key": "again", "wait": 0.1, "next": "first"})"), {}, {} },
        { "each of a list together", Alone(
            R"({"key": "first", "for_each": "doors", "as": "one", "in_turn": false, "do": "pause", "next": "again"},
               {"key": "pause", "wait": {"between": [0.1, 0.6]}, "next": "light"},
               {"key": "light", "hold": "test.lamp", "arguments": {"target": {"result": "one"}, "amount": 1}, "next": "more"},
               {"key": "more", "wait": 0.2, "next": "open"},
               {"key": "open", "verb": "test.open", "arguments": {"target": {"result": "one"}, "amount": 2}},
               {"key": "again", "wait": 5})"), {}, {} },
        { "the first of two", Alone(
            R"({"key": "first", "first_of": [{"do": "told", "then": "won"}, {"do": "lit", "then": "lost"}]},
               {"key": "told", "wait_for": "logic.signalled", "with": {"signal": {"tag": "Lift.Stop"}}}, )"
            + Holding("lit", 1, R"(, "next": "late")") + R"(, {"key": "late", "wait": 0.5}, )"
            + Opening("won", "1", R"(, "next": "first")") + ", " + Opening("lost", "2", R"(, "next": "first")")),
          SignalNowAndThen, {} },
        { "all of two, one a graph", Alone(
            R"({"key": "first", "all_of": ["near", "far"], "next": "first_again"},
               {"key": "near", "graph": {"data": "asset://graphs/inner.sdata"}, "slots": {"target": {"slot": "door"}}},
               {"key": "far", "graph": {"data": "asset://graphs/inner.sdata"}, "slots": {"target": {"port": "self"}},
                "parameters": [{"key": "amount", "value": 5}]},
               {"key": "first_again", "wait": 0.1, "next": "first"})"), {}, {} },
        { "states, their holds and exits", std::format(
            R"({{"slots": [{{"key": "door"}}, {{"key": "doors", "most": 8}}], "states": [
                {{"key": "one", "holds": [{0}, {1}], "exits": [
                    {{"key": "stop", "on_event": "logic.signalled", "with": {{"signal": {{"tag": "Lift.Stop"}}}}, "to": "three"}},
                    {{"key": "on", "on_event": "logic.signalled", "to": "two"}}],
                  "steps": [{{"key": "begin", "on_enter": true, "next": "pause"}}, {{"key": "pause", "wait": 0.1, "next": "say"}},
                      {2}, {{"key": "linger", "wait": 0.6}}]}},
                {{"key": "two", "holds": [{0}, {3}], "steps": [{4}]}},
                {{"key": "three", "holds": [{3}], "steps": [{5}]}}]}})",
            Holding("same", 1), Holding("old", 2), Opening("say", "4", R"(, "next": "linger")"), Holding("new", 3), Later(0.5, "one"),
            Later(0.2, "two")), SignalNowAndThen, {} },
        { "what earlier steps answered and variables hold", Alone(
            R"({"key": "first", "wait_for": "logic.signalled", "as": "told", "next": "keep"},
               {"key": "keep", "set": "who", "to": {"result": "told", "member": "instigator"}, "next": "count"},
               {"key": "count", "set": "n", "to": 7, "next": "open"}, )"
            + Opening("open", R"({"variable": "n"})", R"(, "as": "door_opened", "next": "pause")")
            + R"(, {"key": "pause", "wait": 0.3, "next": "again"},
               {"key": "again", "verb": "test.open", "arguments": {"target": {"result": "door_opened"}, "amount": 3}, "next": "told_who"},
               {"key": "told_who", "verb": "test.open", "arguments": {"target": {"variable": "who"}, "amount": 4}, "next": "first"})"),
          SignalNowAndThen, {} },
        { "events that came together", Alone(
            R"({"key": "first", "wait_for": "logic.signalled", "next": "pause"}, {"key": "pause", "wait": 0.2, "next": "say"}, )"
            + Opening("say", "1", R"(, "next": "first")")
            + R"(, {"key": "each", "on_signal": "Test.Red", "if_running": "restart", "next": "slow"}, {"key": "slow", "wait": 0.5, "next": "said"}, )"
            + Opening("said", "2")),
          [](RunningLogicGraphs& world, EntityId gate, int tick) {
              for (int i = 0; tick % 5 == 2 && i < 3; ++i)
                  (void)world.Signal(gate);
          }, {} },
        { "conditions, and a hold that completes", Alone(
            R"({"key": "first", "hold": "test.task", "arguments": {"target": {"port": "self"}}, "next": "until"},
               {"key": "until", "wait_until": [{"query": "test.ready"}], "next": "done"},
               {"key": "done", "wait_hold": "first", "next": "well", "failed": "badly"}, )"
            + Opening("well", "1") + ", " + Opening("badly", "2")), {},
          [](RunningLogicGraphs& world, int tick) {
              world.Doors.Ready = tick >= 6;
              world.Tasks.SetAll(tick >= 9 ? LeaseStanding::Completed : LeaseStanding::Held);
          } },
    };
}

constexpr int kTicks = 24;

// Saved after tick `after`, or as late as just before the next, and gone on with in another World.
std::vector<std::string> PlayedWithASave(const Play& play, int after, bool late)
{
    std::vector<std::string> did;
    std::string saved;
    {
        Stage first(play);
        for (int tick = 1; tick <= after; ++tick)
        {
            first.Happen(tick);
            did.push_back(first.Run(tick));
        }
        if (late)
            first.Happen(after + 1);
        saved = first.Save();
    }
    Stage second(play, after % 2 == 0 ? 0 : after * 31);
    second.Restore(saved);
    for (int tick = after + 1; tick <= kTicks; ++tick)
    {
        if (tick != after + 1 || !late)
            second.Happen(tick);
        did.push_back(second.Run(tick));
    }
    return did;
}
} // namespace

TEST(LogicGraphRemembering, GoesOnFromASaveTakenAtAnyTickAsIfItHadNeverStopped)
{
    for (const Play& play : Plays())
    {
        std::vector<std::string> whole;
        Stage stage(play);
        for (int tick = 1; tick <= kTicks; ++tick)
        {
            stage.Happen(tick);
            whole.push_back(stage.Run(tick));
        }
        ASSERT_TRUE(std::ranges::any_of(whole, [](const std::string& did) { return Says(did, "opened "); }))
            << play.Name << " does nothing";
        for (int after = 1; after < kTicks; ++after)
            for (const bool late : { false, true })
                ASSERT_EQ(PlayedWithASave(play, after, late), whole)
                    << play.Name << ", saved after tick " << after << (late ? " and what happened next" : "");
    }
}

TEST(LogicGraphRemembering, WhatIsSavedReadsBackAsItWasUntilTheGraphRuns)
{
    for (const Play& play : Plays())
    {
        Stage first(play);
        for (int tick = 1; tick <= 7; ++tick)
        {
            first.Happen(tick);
            (void)first.Run(tick);
        }
        const std::string saved = first.Save();
        ASSERT_FALSE(saved.empty());
        Stage second(play);
        second.World.Awake = {};
        second.Restore(saved);
        EXPECT_EQ(second.Save(), saved) << play.Name << ": a save of a graph whose zone has not run yet";
        second.World.Tick(3);
        EXPECT_EQ(second.Save(), saved) << play.Name;
    }
}

namespace
{
constexpr std::string_view kSavedPath = "asset://graphs/saved.sdata";

// The graph a scene names: a lamp is held while it waits half a second in its first state.
class SavedGraphAsset
{
public:
    explicit SavedGraphAsset(RunningLogicGraphs& world)
        : Known(world.Logging)
        , Loader(world.Logging, &world.Types, &world.Schemas, &world.Data)
        , Assets(world.Logging, Known)
    {
        AssetRecord record;
        record.Type = AssetType::Data;
        record.SourceKind = AssetSourceKind::File;
        record.Path = std::string(kSavedPath);
        record.Content = MemoryContent(R"({"type": "logic.graph", "version": 1, "data": {"states": [
            {"key": "one", "holds": [{"key": "lit", "hold": "test.lamp", "arguments": {"target": {"port": "self"}, "amount": 1}}],
             "steps": [{"key": "enter", "on_enter": true, "next": "rest"}, {"key": "rest", "wait": 0.5, "next": "go"},
                {"key": "go", "go_to": "two"}]},
            {"key": "two"}]}})");
        EXPECT_TRUE(Known.Register(record));
        RegisterAssetKind(Assets, AssetType::Data, Loader, &world.Data);
        world.Entities.SetResource(Assets.Stores());
    }

    AssetRegistry Known;
    DataAssetLoader Loader;
    AssetSystem Assets;
};

// Reads and writes the component as a scene and a save do.
class SavedGraphs
{
public:
    static constexpr std::string_view kPath = kSavedPath;

    ~SavedGraphs() { World.Entities.DestroyEntity(Gate); }

    bool Read(const JsonValue& json)
    {
        JsonReadArchive archive(json);
        return Serializer->LoadIntoWorld(archive, Gate, World.Entities, Context);
    }

    JsonValue Written(SceneRecordPurpose purpose)
    {
        Context.Purpose = purpose;
        JsonWriteArchive archive;
        EXPECT_TRUE(Serializer->Save(archive, Gate, World.Entities, Context));
        return archive.TakeValue();
    }

    RunningLogicGraphs World;
    SavedGraphAsset Asset{ World };
    SceneSerializationContext Context{ World.Logging, &Asset.Assets };
    std::unique_ptr<IComponentSerializer> Serializer = MakeLogicGraphSerializer();
    EntityId Gate = World.Named(kGate);
};

// One zone of a level, whose memory is kept while it is away, and in it one entity with the graph.
class GraphInAZone
{
public:
    static constexpr ZoneId kHall{ 0x91 };

    GraphInAZone()
    {
        Store().KeepLevelState();
        Scope = Store().Scope({ .Kind = LevelKind::World, .Name = "tower" }, kHall);
        Entities().SetResource(ZoneStateSerialization{ .Serializers = &Serializers, .Context = &Context });
    }
    ~GraphInAZone()
    {
        if (Runtime.FindZone(kHall) != nullptr)
            Detach();
    }

    void Import()
    {
        EntityBuildPackage package;
        const PackageEntityId gate = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(gate, { PersistentEntityId{ kGate } }));
        EXPECT_TRUE(package.SetPersistentId(gate, PersistentEntityId{ kGate }));
        EXPECT_TRUE(package.SetSerializedComponent(gate, ResolveComponentTypeId<LogicGraph>(),
                                                   *JsonParse(std::format(R"({{"graph": "{}"}})", kSavedPath))));
        constexpr ZoneParticipation logic{ .Visible = false, .Physics = false, .Logic = true, .Audio = false };
        ZoneImportError error;
        ASSERT_TRUE(ImportZonePackage(Runtime, Schema, kHall, package, Serializers, Context, logic, &error, Scope))
            << error.Message;
        FinishResidency();
        Graphs.Awake.Add(Runtime.FindZone(kHall)->Partition);
    }
    void Detach()
    {
        ASSERT_TRUE(Runtime.RequestDetach(kHall));
        FinishResidency();
        Graphs.Awake = {};
    }

    [[nodiscard]] EntityId Gate()
    {
        return Entities().GetResource<PersistentEntityIndex>().TryResolve(PersistentEntityId{ kGate });
    }
    // How many ticks go by before the graph is in its second state.
    int TicksToTwo()
    {
        int ticks = 0;
        for (; Graphs.StateOf(Gate()) != "two" && ticks < 20; ++ticks)
            Graphs.Tick();
        return ticks;
    }

private:
    static WorldComponentSchema EngineSchema(ComponentSerializerRegistry& serializers)
    {
        WorldComponentSchema schema;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }
    World& Entities() { return Runtime.Entities(); }
    ZoneStateStore& Store() { return Entities().GetResource<ZoneStateStore>(); }
    void FinishResidency()
    {
        Runtime.FlushLifecycleRequests();
        (void)Runtime.BeginResidencyProcessing();
        Runtime.FinalizeResidencyProcessing();
    }

    ComponentSerializerRegistry Serializers;
    WorldComponentSchema Schema = EngineSchema(Serializers);
    RuntimeWorld Runtime{ Schema };

public:
    RunningLogicGraphs Graphs{ &Runtime.Entities() };

private:
    SavedGraphAsset Asset{ Graphs };
    SceneSerializationContext Context{ Graphs.Logging, &Asset.Assets };
    ZoneStateScope Scope;
};
} // namespace

TEST(LogicGraphRemembering, ASaveOfTheComponentCarriesHowFarItGotAndASceneDoesNot)
{
    const JsonValue authored = *JsonParse(std::format(R"({{"graph": "{}"}})", SavedGraphs::kPath));
    SavedGraphs first;
    ASSERT_TRUE(first.Read(authored));
    EXPECT_EQ(first.Written(SceneRecordPurpose::Save).Find("running"), nullptr) << "it has not begun";
    first.World.Tick(3);
    ASSERT_EQ(first.World.StateOf(first.Gate), "one");
    EXPECT_EQ(first.Written(SceneRecordPurpose::Authoring).Find("running"), nullptr);
    const JsonValue saved = first.Written(SceneRecordPurpose::Save);
    ASSERT_NE(saved.Find("running"), nullptr);

    SavedGraphs second;
    ASSERT_TRUE(second.Read(saved));
    int ticks = 0;
    for (; second.World.StateOf(second.Gate) != "two" && ticks < 10; ++ticks)
        second.World.Tick();
    int left = 0;
    for (; first.World.StateOf(first.Gate) != "two" && left < 10; ++left)
        first.World.Tick();
    EXPECT_EQ(ticks, left);
    EXPECT_LT(ticks, 5) << "it did not wait the whole time again";
}

TEST(LogicGraphRemembering, AZoneThatUnloadsLetsGoAndTheGraphGoesOnWhenItComesBack)
{
    GraphInAZone stayed;
    stayed.Import();
    const int whole = stayed.TicksToTwo();

    GraphInAZone hall;
    hall.Import();
    hall.Graphs.Tick(3);
    ASSERT_EQ(hall.Graphs.Lamps.Held.size(), 1u);
    const EntityId before = hall.Gate();

    hall.Detach();
    hall.Graphs.Tick(30);
    EXPECT_FALSE(hall.Gate().IsValid());
    EXPECT_TRUE(hall.Graphs.Lamps.Held.empty());
    EXPECT_EQ(hall.Graphs.Lamps.TimesLetGo, 1u);
    EXPECT_EQ(hall.Graphs.Verbs->LeasesHeld(), 0u);

    hall.Import();
    hall.Graphs.Tick();
    ASSERT_EQ(hall.Graphs.Lamps.Held.size(), 1u);
    EXPECT_EQ(hall.Graphs.Lamps.Held.front().Target, hall.Gate());
    EXPECT_NE(hall.Gate(), before);
    EXPECT_EQ(3 + 1 + hall.TicksToTwo(), whole) << "neither from the beginning nor as if time had gone by";
    EXPECT_TRUE(hall.Graphs.Lamps.Held.empty());
}

TEST(LogicGraphRemembering, AComponentWhoseSaveOfItsRunIsBrokenStartsFromItsBeginning)
{
    SavedGraphs graphs;
    ASSERT_TRUE(graphs.Read(*JsonParse(std::format(R"({{"graph": "{}", "running": {{"parts": 3}}}})", SavedGraphs::kPath))));
    EXPECT_GT(graphs.World.Log.Count("it starts from its beginning"), 0u);
    graphs.World.Tick();
    EXPECT_EQ(graphs.World.StateOf(graphs.Gate), "one");
}

TEST(LogicGraphRemembering, AComponentReadOverARunningGraphWithoutHowFarItGotStartsFromItsBeginning)
{
    const JsonValue authored = *JsonParse(std::format(R"({{"graph": "{}"}})", SavedGraphs::kPath));
    SavedGraphs graphs;
    ASSERT_TRUE(graphs.Read(authored));
    for (int ticks = 0; graphs.World.StateOf(graphs.Gate) != "two" && ticks < 10; ++ticks)
        graphs.World.Tick();
    ASSERT_EQ(graphs.World.StateOf(graphs.Gate), "two");
    ASSERT_TRUE(graphs.Read(authored));
    EXPECT_EQ(graphs.Written(SceneRecordPurpose::Save).Find("running"), nullptr);
    graphs.World.Tick();
    EXPECT_EQ(graphs.World.StateOf(graphs.Gate), "one");
}

TEST(LogicGraphRemembering, AStateThatStartedAgainAndHasNotRunSinceIsSavedAsItStands)
{
    constexpr std::string_view path = "asset://graphs/restarted.sdata";
    const auto graph = [](std::string_view waits) {
        return std::format(R"({{"states": [{{"key": "only", "steps": [{{"key": "begin", "on_enter": true, "next": "say"}},
            {{"key": "say", "verb": "test.open", "arguments": {{"target": {{"port": "self"}}, "amount": 1}}, "next": "{0}"}},
            {{"key": "{0}", "wait": 5}}]}}]}})", waits);
    };
    RunningLogicGraphs world;
    (void)world.Place(R"({"variables": [{"key": "n", "type": "number"}], "states": [{"key": "only", "steps": [
        {"key": "begin", "on_enter": true, "next": "pause"}, {"key": "pause", "wait": 0, "next": "set"},
        {"key": "set", "set": "n", "to": 1, "next": "pause"}]}]})", {}, 0x01);
    ASSERT_EQ(world.Load(path, graph("pause")), "");
    const EntityId gate = world.PlaceLoaded(path, {}, kGate);
    world.Tick(3);
    ASSERT_EQ(world.Doors.Opened.size(), 1u);

    world.System->SetStepBudget(1);
    ASSERT_EQ(world.Load(path, graph("rest")), "");
    world.Tick();
    ASSERT_EQ(world.Doors.Opened.size(), 1u) << "the other graph took the tick's steps";
    const std::optional<JsonValue> saved = SavedLogicGraphProgress(world.Entities, gate);
    ASSERT_TRUE(saved.has_value());

    RunningLogicGraphs loaded;
    ASSERT_EQ(loaded.Load(path, graph("rest")), "");
    const EntityId back = loaded.PlaceLoaded(path, {}, kGate);
    ASSERT_TRUE(LoadLogicGraphProgress(loaded.Entities, back, *saved));
    EXPECT_EQ(JsonStringify(*SavedLogicGraphProgress(loaded.Entities, back)), JsonStringify(*saved));
    loaded.Tick(3);
    EXPECT_EQ(loaded.Doors.Opened.size(), 1u);
    EXPECT_EQ(loaded.Log.Count("starts again"), 0u);
}

TEST(LogicGraphRemembering, AStepSaidNotToHaveRunThatStartedOthersStartsItsStateAgain)
{
    const Play play{ "both", Alone(R"({"key": "first", "all_of": ["left", "right"]}, {"key": "left", "wait": 5},
        {"key": "right", "wait": 5})"), {}, {} };
    Stage first(play);
    (void)first.Run(1);
    JsonValue saved = *JsonParse(first.Save());
    JsonValue::Object& members = saved.AsObject();
    const auto flows = std::ranges::find(members, "flows", [](const auto& member) { return std::string_view(member.first); });
    ASSERT_NE(flows, members.end());
    ASSERT_EQ(flows->second.AsArray().size(), 3u);
    flows->second.AsArray().front().AsObject().emplace_back("ready", true);
    Stage second(play);
    second.Restore(JsonStringify(saved));
    (void)second.Run(2);
    EXPECT_EQ(second.World.Log.Count("state 'only' starts again"), 1u);
    EXPECT_EQ(JsonParse(second.Save())->Find("flows")->AsArray().size(), 3u);
}

TEST(LogicGraphRemembering, AValueWithoutANameIsNobodys)
{
    const Play play{ "opens", Alone(R"({"key": "first", "wait": 0.1, "next": "say"}, )" + Opening("say", "1")), {}, {} };
    Stage whole(play);
    (void)whole.Run(1);
    Stage stage(play);
    JsonValue saved = *JsonParse(whole.Save());
    JsonValue::Object& members = saved.AsObject();
    const auto values = std::ranges::find(members, "values", [](const auto& member) { return std::string_view(member.first); });
    ASSERT_NE(values, members.end());
    values->second.AsArray().insert(values->second.AsArray().begin(), *JsonParse(R"({"value": {"text": "x"}})"));
    stage.Restore(JsonStringify(saved));
    for (int tick = 2; tick <= 6; ++tick)
        EXPECT_EQ(stage.Run(tick), whole.Run(tick));
}

TEST(LogicGraphRemembering, OneThatHasEndedStaysEnded)
{
    const Play play{ "ends", R"({"states": [{"key": "one", "steps": [
        {"key": "enter", "on_enter": true, "next": "rest"}, {"key": "rest", "wait": 0.2, "next": "over"}, {"key": "over", "end": true}]}]})", {}, {} };
    Stage first(play);
    first.World.Tick(4);
    ASSERT_EQ(first.World.StateOf(first.Gate), "ended");
    EXPECT_EQ(first.Save(), R"({"ended":true})");
    Stage second(play);
    second.Restore(first.Save());
    second.World.Tick(5);
    EXPECT_EQ(second.World.StateOf(second.Gate), "ended");
}

TEST(LogicGraphRemembering, OneThatHasNotBegunSavesNothing)
{
    const Play play{ "waits", R"({"states": [{"key": "one"}]})", {}, {} };
    const Stage stage(play);
    EXPECT_EQ(stage.Save(), "");
}

TEST(LogicGraphRemembering, EachOfAListGoesOnWithTheListItBeganWith)
{
    const Play play{ "list", Alone(
        R"({"key": "first", "for_each": "doors", "as": "one", "in_turn": true, "do": "open", "next": "end"},
           {"key": "open", "verb": "test.open", "arguments": {"target": {"result": "one"}, "amount": 1}, "next": "pause"},
           {"key": "pause", "wait": 0.2}, {"key": "end", "end": true})"), {}, {} };
    Stage first(play);
    std::vector<std::string> did{ first.Run(1) };
    SetEntitySlots(first.World.Entities, first.Gate, std::array{ SlotNamed("doors", { 0x23 }), SlotNamed("door", { 0x22 }) });
    Stage second(play);
    SetEntitySlots(second.World.Entities, second.Gate, std::array{ SlotNamed("doors", { 0x23 }), SlotNamed("door", { 0x22 }) });
    second.Restore(first.Save());
    for (int tick = 2; tick < 10; ++tick)
    {
        did.push_back(first.Run(tick));
        EXPECT_EQ(second.Run(tick), did.back());
    }
    std::string opened;
    for (const std::string& line : did)
        opened += line;
    EXPECT_TRUE(Says(opened, "33:1") && Says(opened, "34:1") && Says(opened, "35:1")) << opened;
}

TEST(LogicGraphRemembering, WhatIsAnnouncedBetweenALoadAndTheFirstTickIsSavedWithTheGraph)
{
    const Play play{ "waits", Alone(
        R"({"key": "first", "wait_for": "logic.signalled", "with": {"signal": {"tag": "Test.Red"}}, "next": "won"}, )"
        + Opening("won", "1")), {}, {} };
    Stage first(play);
    (void)first.Run(1);
    const std::string waiting = first.Save();
    Stage second(play);
    second.Restore(waiting);
    (void)second.World.Signal(second.Gate, "Test.Red", second.Gate);
    const std::string told = second.Save();
    EXPECT_NE(told, waiting);
    Stage third(play, 40);
    third.Restore(told);
    EXPECT_EQ(third.Run(2), second.Run(2));
    EXPECT_EQ(third.World.Doors.Opened.size(), 1u);
}

TEST(LogicGraphRemembering, ASaveThatDoesNotHangTogetherIsRefusedWhole)
{
    const Play play{ "list", Alone(R"({"key": "first", "wait": 1})"), {}, {} };
    Stage stage(play);
    for (const std::string_view broken : {
             R"([])",
             R"({"parts": 3})",
             R"({"parts": [{"state": "only", "run_by": 4}]})",
             R"({"parts": [{"state": 7}]})",
             R"({"flows": [{"step": "first"}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "parent": 0}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "parent": 9}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "part": 2}]})",
             R"({"parts": [{"state": "only"}], "holds": [{"step": "first", "flow": 1}]})",
             R"({"parts": [{"state": "only"}], "values": [{"step": "first", "value": {"wrong": 1}}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "remaining_ticks": -1}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "since": -1e300}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "part": 1e30}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "part": 0.5}]})",
             R"({"parts": [{"state": "only"}], "flows": [{"step": "first", "list_places": [-1]}]})",
             R"({"parts": [{"state": "only"}], "holds": [{"step": "first", "given": [1]}]})",
             R"({"parts": [{"state": "only"}], "choices": [{"step": "first", "next": 32}]})" })
        EXPECT_FALSE(LoadLogicGraphProgress(stage.World.Entities, stage.Gate, *JsonParse(broken))) << broken;
    (void)stage.Run(1);
    EXPECT_EQ(std::ranges::count(stage.World.DidOn(stage.Gate), "started"), 1);
}

TEST(LogicGraphRemembering, AnEditKeepsTheLeasesThatStillAskForTheSame)
{
    RunningLogicGraphs world;
    const auto graph = [](double amount, std::string_view more) {
        return std::format(R"({{"slots": [{{"key": "door"}}], "states": [{{"key": "one", "holds": [{}, {}{}]}}]}})",
                           Holding("same", 1), Holding("turned", amount), more);
    };
    (void)world.Named(0x22);
    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph(2, "")), "");
    (void)world.PlaceLoaded("asset://graphs/edited.sdata", { SlotNamed("door", { 0x22 }) });
    world.Tick();
    ASSERT_EQ(world.Lamps.Held.size(), 2u);
    const LeaseOwner same = world.Lamps.Held.front().Owner;

    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph(3, ", " + Holding("new", 4))), "");
    world.Tick();
    EXPECT_EQ(world.Lamps.TimesLetGo, 1u) << "only the one that asks for another amount";
    EXPECT_EQ(world.Lamps.TimesTaken, 4u);
    ASSERT_EQ(world.Lamps.Held.size(), 3u);
    EXPECT_EQ(world.Lamps.Held.front().Owner, same);

    ASSERT_EQ(world.Load("asset://graphs/edited.sdata",
                         std::format(R"({{"slots": [{{"key": "door"}}], "states": [{{"key": "one", "holds": [{}]}}]}})", Holding("new", 4))), "");
    world.Tick();
    EXPECT_EQ(world.Lamps.TimesTaken, 4u) << "moving to another place in the table is not another hold";
    ASSERT_EQ(world.Lamps.Held.size(), 1u);
    EXPECT_EQ(world.Lamps.Held.front().Amount, 4.0);
    EXPECT_EQ(world.Verbs->LeasesHeld(), 1u);
}

namespace
{
constexpr const char* kEdited = "asset://graphs/edited.sdata";

// Holds a lamp on `slot` with the amount the variable had as it began; the variable is another right after.
std::string HoldingWhatChanges(std::string_view slot, std::string_view more = {})
{
    return std::format(R"({{"slots": [{{"key": "door"}}, {{"key": "window"}}],
        "variables": [{{"key": "n", "type": "number", "starts": 1}}], "states": [{{"key": "only",
        "holds": [{{"key": "lit", "hold": "test.lamp", "arguments": {{"target": {{"slot": "{}"}}, "amount": {{"variable": "n"}}}}}}{}],
        "steps": [{{"key": "begin", "on_enter": true, "next": "set"}}, {{"key": "set", "set": "n", "to": 6}}]}}]}})", slot, more);
}
} // namespace

TEST(LogicGraphRemembering, AnEditKeepsALeaseWhoseVariableHasChangedSinceAndNotOneThatIsForSomeoneElseNow)
{
    RunningLogicGraphs world;
    const EntityId door = world.Named(0x22);
    const EntityId window = world.Named(0x23);
    ASSERT_EQ(world.Load(kEdited, HoldingWhatChanges("door")), "");
    (void)world.PlaceLoaded(kEdited, { SlotNamed("door", { 0x22 }), SlotNamed("window", { 0x23 }) });
    world.Tick(2);
    ASSERT_EQ(world.Lamps.Targets(), std::vector{ door });

    ASSERT_EQ(world.Load(kEdited, HoldingWhatChanges("door", ", " + Holding("new", 4))), "");
    world.Tick();
    EXPECT_EQ(world.Lamps.TimesLetGo, 0u) << "a variable that changed is not an edit";
    ASSERT_EQ(world.Lamps.Held.size(), 2u);
    EXPECT_EQ(world.Lamps.Held.front().Amount, 1.0);

    ASSERT_EQ(world.Load(kEdited, HoldingWhatChanges("window")), "");
    world.Tick();
    EXPECT_EQ(world.Lamps.TimesLetGo, 2u);
    EXPECT_EQ(world.Lamps.Targets(), std::vector{ window });
    EXPECT_EQ(world.Verbs->LeasesHeld(), 1u);
}

TEST(LogicGraphRemembering, AHoldIsGivenWhatASaveSaysAndTheRestIsReadAnew)
{
    const auto play = [](std::string_view amount) {
        return Play{ "one hold", std::format(R"({{"slots": [{{"key": "door"}}, {{"key": "doors", "most": 8}}],
            "variables": [{{"key": "n", "type": "number", "starts": 3}}], "states": [{{"key": "only",
            "holds": [{{"key": "lit", "hold": "test.lamp", "arguments": {{"target": {{"slot": "door"}}, "amount": {}}}}}]}}]}})", amount), {}, {} };
    };
    const Play constant = play("1");
    const Play variable = play(R"({"variable": "n"})");
    Stage first(constant);
    (void)first.Run(1);
    Stage second(variable);
    second.Restore(first.Save());
    (void)second.Run(2);
    ASSERT_EQ(second.World.Lamps.Held.size(), 1u);
    EXPECT_EQ(second.World.Lamps.Held.front().Amount, 3.0);
    EXPECT_EQ(second.World.Lamps.Held.front().Target, first.World.Lamps.Held.front().Target);
}

TEST(LogicGraphRemembering, AHoldThatSettledSinceTheLastTickIsSavedAsSettledAndNotTakenAgain)
{
    const Play play{ "a task that is waited for", Alone(
        R"({"key": "first", "hold": "test.task", "arguments": {"target": {"slot": "door"}}, "next": "done"},
           {"key": "done", "wait_hold": "first", "next": "well", "failed": "badly"}, )"
        + Opening("well", "1") + ", " + Opening("badly", "2")), {}, {} };
    for (const auto& [stands, opens] : { std::pair{ LeaseStanding::Completed, 1.0 }, std::pair{ LeaseStanding::Failed, 2.0 } })
    {
        Stage first(play);
        (void)first.Run(1);
        ASSERT_EQ(first.World.Tasks.Held.size(), 1u);
        first.World.Tasks.SetAll(stands);
        Stage second(play);
        second.Restore(first.Save());
        (void)second.Run(2);
        EXPECT_EQ(second.World.Tasks.TimesTaken, 0u);
        EXPECT_EQ(second.World.Amounts(), std::vector{ opens });
    }
}

TEST(LogicGraphRemembering, AHoldWhoseEntityWentSinceTheLastTickIsTakenAgainWhereItIsBack)
{
    const Play play{ "one lamp", Alone(Holding("first", 1)), {}, {} };
    Stage first(play);
    (void)first.Run(1);
    ASSERT_EQ(first.World.Lamps.Held.size(), 1u);
    first.World.Entities.DestroyEntity(first.World.Lamps.Held.front().Target);
    Stage second(play);
    second.Restore(first.Save());
    (void)second.Run(2);
    EXPECT_EQ(second.World.Lamps.Held.size(), 1u);
}

TEST(LogicGraphRemembering, ALoadOverAGraphThatRunsLetsGoOfWhatItHeldAndGoesOnFromTheSave)
{
    for (const Play& play : Plays())
    {
        Stage stage(play);
        std::string saved;
        for (int tick = 1; tick <= 14; ++tick)
        {
            stage.Happen(tick);
            (void)stage.Run(tick);
            if (tick == 7)
                saved = stage.Save();
        }
        Stage fresh(play);
        stage.Restore(saved);
        fresh.Restore(saved);
        for (int tick = 8; tick <= kTicks; ++tick)
        {
            stage.Happen(tick);
            fresh.Happen(tick);
            ASSERT_EQ(stage.Run(tick), fresh.Run(tick)) << play.Name;
            ASSERT_EQ(stage.World.Verbs->LeasesHeld(), fresh.World.Verbs->LeasesHeld()) << play.Name << " after " << tick;
        }
    }
}

TEST(LogicGraphRemembering, AnEditOfHowManyASlotTakesStartsOnlyWhatIsPastItAgain)
{
    RunningLogicGraphs world;
    const auto graph = [](int most) {
        return std::format(R"({{"slots": [{{"key": "doors", "most": {}}}], "states": [{{"key": "only", "steps": [
            {{"key": "begin", "on_enter": true, "next": "each"}},
            {{"key": "each", "for_each": "doors", "as": "one", "in_turn": false, "do": "light"}},
            {{"key": "light", "hold": "test.lamp", "arguments": {{"target": {{"result": "one"}}, "amount": 1}}, "next": "pause"}},
            {{"key": "pause", "wait": 50}}]}}]}})", most);
    };
    for (const std::uint64_t door : { 0x21, 0x22, 0x23 })
        (void)world.Named(door);
    ASSERT_EQ(world.Load(kEdited, graph(8)), "");
    (void)world.PlaceLoaded(kEdited, { SlotNamed("doors", { 0x21, 0x22, 0x23 }) });
    world.Tick();
    ASSERT_EQ(world.Lamps.Held.size(), 3u);

    ASSERT_EQ(world.Load(kEdited, graph(3)), "");
    world.Tick();
    EXPECT_EQ(world.Lamps.TimesTaken, 3u);
    EXPECT_EQ(world.Lamps.TimesLetGo, 0u) << "all three still have their place";

    ASSERT_EQ(world.Load(kEdited, graph(2)), "");
    world.Tick();
    EXPECT_GT(world.Log.Count("state 'only' starts again"), 0u);
    EXPECT_EQ(world.Lamps.Held.size(), 2u);
    EXPECT_EQ(world.Verbs->LeasesHeld(), 2u);

    ASSERT_EQ(world.Load(kEdited, graph(8)), "");
    world.Tick();
    EXPECT_EQ(world.Lamps.Held.size(), 2u) << "it goes on with the list it began with";
}

TEST(LogicGraphRemembering, ASlotAnEditAddsToAGraphInsideIsFilledFromTheStepThatRunsIt)
{
    RunningLogicGraphs world;
    const auto load = [&](std::string_view slots, std::string_view opened, std::string_view fills) {
        EXPECT_EQ(world.Load("asset://graphs/inside.sdata", std::format(R"({{"slots": [{{"key": "target"}}{}], "states": [{{"key": "one",
            "steps": [{{"key": "enter", "on_enter": true, "next": "rest"}}, {{"key": "rest", "wait": 0.3, "next": "open"}},
            {{"key": "open", "verb": "test.open", "arguments": {{"target": {{"slot": "{}"}}, "amount": 1}}}}]}}]}})", slots, opened)), "");
        EXPECT_EQ(world.Load(kEdited, std::format(R"({{"slots": [{{"key": "door"}}, {{"key": "window"}}], "states": [{{"key": "only",
            "steps": [{{"key": "begin", "on_enter": true, "next": "inner"}},
            {{"key": "inner", "graph": {{"data": "asset://graphs/inside.sdata"}}, "slots": {{"target": {{"slot": "door"}}{}}}}}]}}]}})", fills)), "");
    };
    const EntityId door = world.Named(0x22);
    const EntityId window = world.Named(0x23);
    load("", "target", "");
    (void)world.PlaceLoaded(kEdited, { SlotGiven("door", { door }), SlotGiven("window", { window }) });
    world.Tick(2);
    load(R"(, {"key": "other"})", "other", R"(, "other": {"slot": "window"})");
    world.Tick(4);
    ASSERT_EQ(world.Doors.Opened.size(), 1u);
    EXPECT_EQ(world.Doors.Opened.front().Target, window);
}

TEST(LogicGraphRemembering, WhatWasAnnouncedAtAnEntityIsHeardThoughItGotItsIdentityAfterTheLoad)
{
    const Play play{ "waits", Alone(R"({"key": "first", "wait_for": "logic.signalled", "next": "won"}, )" + Opening("won", "1")), {}, {} };
    Stage first(play);
    (void)first.Run(1);
    ASSERT_EQ(first.World.Signal(first.Gate), 1u);
    const std::string saved = first.Save();
    Stage second(play);
    second.World.Entities.RemoveComponent<PersistentIdComponent>(second.Gate);
    second.Restore(saved);
    second.World.Entities.AddComponent<PersistentIdComponent>(second.Gate, PersistentIdComponent{ PersistentEntityId{ kGate } });
    (void)second.Run(2);
    EXPECT_EQ(second.World.Doors.Opened.size(), 1u);
}

TEST(LogicGraphRemembering, AStateWhoseStepIsGoneStartsAgainAndAGraphWhoseStateIsGone)
{
    RunningLogicGraphs world;
    const auto graph = [](std::string_view state, std::string_view waits, double seconds) {
        return std::format(R"({{"states": [{{"key": "begin_here", "steps": [{3}]}},
            {{"key": "{0}", "steps": [{{"key": "begin", "on_enter": true, "next": "say"}},
                {{"key": "say", "verb": "test.open", "arguments": {{"target": {{"port": "self"}}, "amount": 1}}, "next": "{1}"}},
                {{"key": "{1}", "wait": {2}}}]}}]}})", state, waits, seconds, Later(0.1, state));
    };
    const char* path = "asset://graphs/edited.sdata";
    ASSERT_EQ(world.Load(path, graph("busy", "pause", 5)), "");
    const EntityId gate = world.PlaceLoaded(path);
    world.Tick(4);
    ASSERT_EQ(world.StateOf(gate), "busy");
    ASSERT_EQ(world.Doors.Opened.size(), 1u);

    ASSERT_EQ(world.Load(path, graph("busy", "pause", 8)), "");
    world.Tick(3);
    EXPECT_EQ(world.Doors.Opened.size(), 1u) << "its step is still there";

    ASSERT_EQ(world.Load(path, graph("busy", "rest", 5)), "");
    world.Tick();
    EXPECT_EQ(world.StateOf(gate), "busy");
    EXPECT_EQ(world.Doors.Opened.size(), 2u) << "the state began again";
    EXPECT_TRUE(world.Log.Count("state 'busy' starts again: step 'busy/pause' is gone") > 0);

    ASSERT_EQ(world.Load(path, graph("idle", "rest", 5)), "");
    world.Tick();
    EXPECT_EQ(world.StateOf(gate), "begin_here");
    EXPECT_TRUE(world.Log.Count("it starts from its beginning: state 'busy' is gone") > 0);
}

TEST(LogicGraphRemembering, AVariableAnEditAddsStartsAsItWouldHaveAndTheOthersKeepTheirValue)
{
    RunningLogicGraphs world;
    const auto graph = [](std::string_view more, std::string_view second) {
        return std::format(R"({{"variables": [{{"key": "n", "type": "number", "starts": 1}}{0}], "states": [{{"key": "only", "steps": [
            {{"key": "begin", "on_enter": true, "next": "set"}}, {{"key": "set", "set": "n", "to": 6, "next": "wait"}},
            {{"key": "wait", "wait_for": "logic.signalled", "next": "a"}},
            {{"key": "a", "verb": "test.open", "arguments": {{"target": {{"port": "self"}}, "amount": {{"variable": "n"}}}}, "next": "b"}},
            {{"key": "b", "verb": "test.open", "arguments": {{"target": {{"port": "self"}}, "amount": {{"variable": "{1}"}}}}}}]}}]}})",
                           more, second);
    };
    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph("", "n")), "");
    const EntityId gate = world.PlaceLoaded("asset://graphs/edited.sdata");
    world.Tick(2);
    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph(R"(, {"key": "m", "type": "number", "starts": 8})", "m")), "");
    world.Tick();
    (void)world.Signal(gate);
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 6, 8 }));
}

TEST(LogicGraphRemembering, WhatWasLoadedGoesWithItsEntityAndIsNoClients)
{
    const Play play{ "waits", Alone(R"({"key": "first", "wait": 1})"), {}, {} };
    Stage first(play);
    (void)first.Run(1);
    Stage second(play);
    second.World.Awake = {};
    second.Restore(first.Save());
    const LogicGraphProgress& progress = LogicGraphProgressOf(second.World.Entities);
    EXPECT_EQ(progress.Loaded.size(), 1u);
    second.World.Entities.DestroyEntity(second.Gate);
    EXPECT_TRUE(progress.Loaded.empty());
    second.World.Tick();
    EXPECT_TRUE(progress.Running.empty());
}
