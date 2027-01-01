// Records what the ability kit costs: the bytes each actor carries, the ability
// pass per tick over idle and firing actors, presenting them, and the pass,
// attribute resolve and owner removal under many lasting effects. Env-gated;
// scripts/bench_abilities.sh runs it from the profile preset.

#include "BenchRecorder.h"

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityCapacity.h>
#include <abilities/AbilityCueLog.h>
#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityEffectGrants.h>
#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityKit.h>
#include <abilities/AbilityPresentationSystem.h>
#include <abilities/CuePresentationData.h>
#include <abilities/CuePresentationLibrary.h>
#include <app/EngineVocabulary.h>
#include <app/EngineVocabularyBindings.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <authored/WorldVocabulary.h>
#include <controller/LookOrientation.h>
#include <attributes/AttributeRegistry.h>
#include <core/json/JsonParser.h>
#include <effects/EffectRegistry.h>
#include <effects/EffectSystem.h>
#include <input/InputActionRegistry.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <input/InputActionVocabulary.h>
#include <time/ActorTimeSystem.h>
#include <time/SimClock.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <utility>

namespace
{
Bench::Recorder Recorder;
constexpr double kTickSeconds = 1.0 / 60.0;

int Reps(int fallback) { return Bench::RepsFromEnvironment("SENCHA_ABILITY_BENCH_REPS", fallback); }

// An automatic: a pulse every second tick while held, each a cue at the aim.
constexpr std::string_view kAutomatic = R"({
    "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
    "phases": [ { "key": "p_fire", "while": { "every": 2, "first": "on_entry",
                    "ops": [ { "key": "o_muzzle", "op": "cue", "cue": "cue.muzzle", "at": { "port": "aim.origin" } } ] },
                  "then": [ { "key": "t_stop", "on": "release", "to": "end" } ] } ] })";

// A cue at each entity of a full list, every tick while held.
constexpr std::string_view kSweep = R"({
    "input_default": { "action": "Input.PrimaryFire", "policy": "press_release" },
    "locals": [ { "key": "l_near", "type": "entities" } ],
    "phases": [ { "key": "p_fire", "while": { "every": 1, "first": "on_entry",
                    "ops": [ { "key": "o_spark", "op": "cue", "cue": "cue.muzzle", "targets": "l_near" } ] },
                  "then": [ { "key": "t_stop", "on": "release", "to": "end" } ] } ] })";

// Every actor granted the automatic, or what is given in its place, all reading the one local input source;
// each further grant is the same ability under its own key, at a lower priority.
struct Crowd
{
    explicit Crowd(std::size_t actors, std::size_t grantsPerActor = 1, std::string_view given = kAutomatic)
    {
        RegisterAbilityKit(Entities);
        Entities.RegisterComponent<LocalTransform>();
        Entities.RegisterComponent<LookOrientation>();
        Entities.RegisterComponent<InputActionSourceRef>();
        InstallAuthoredVocabulary(Entities);
        (void)Entities.GetResource<GameplayTagRegistry>().RegisterTag("cue.muzzle");
        EXPECT_TRUE(InstallEngineVocabulary(Entities));
        Actions.Rebuild(std::vector<InputActionDefinition>{ { .Name = "Input.PrimaryFire" } });
        Entities.SetResource(InputActionVocabulary{ &Actions, 1 });
        Entities.AddResource<InputActionState>().Configure(1);
        Verbs = std::make_unique<VerbDispatcher>(*FindVerbRegistry(Entities));
        Queries = std::make_unique<AuthoredQueryDispatcher>(*FindAuthoredQueryRegistry(Entities));
        Bindings = std::make_unique<EngineVocabularyBindings>(Entities, Clock, *Verbs);
        Host = AbilityHost{ .Verbs = Verbs.get(), .Queries = Queries.get() };
        Presenter = std::make_unique<AbilityPresentationSystem>(Verbs.get());

        AbilityDeclaration declaration;
        std::vector<AssetRef> dependencies;
        std::vector<AbilityDiagnostic> diagnostics;
        EXPECT_TRUE(CompileAbilityDeclaration(*JsonParse(given), declaration, dependencies, diagnostics));
        AbilityDefinition definition;
        EXPECT_TRUE(ResolveAbilityDeclaration(declaration, "asset://bench/automatic.sdata",
                                              MakeAbilityResolveEnvironment(Entities), definition, diagnostics));
        const AbilityId ability =
            Entities.GetResource<AbilityRegistry>().Define("asset://bench/automatic.sdata", std::move(definition));
        std::vector<std::uint16_t> entries{ Entities.GetResource<AbilityGrantEntries>().Intern({ "g", ability, {} }) };
        for (std::size_t g = 1; g < grantsPerActor; ++g)
        {
            AbilityBindingDecl lower;
            lower.Priority = -static_cast<std::int32_t>(g);
            entries.push_back(Entities.GetResource<AbilityGrantEntries>().Intern({ std::format("g{}", g), ability, lower }));
        }
        for (std::size_t i = 0; i < actors; ++i)
        {
            const EntityId actor = Entities.CreateEntity();
            Entities.AddComponent<LocalTransform>(actor, LocalTransform{});
            Entities.AddComponent<LookOrientation>(actor, LookOrientation{});
            Entities.AddComponent<InputActionSourceRef>(actor, InputActionSourceRef{});
            Entities.AddComponent<AbilityGrants>(actor, AbilityGrants{});
            for (const std::uint16_t entry : entries)
                EXPECT_TRUE(
                    GrantAbility(Entities, actor, ability, AbilityGrantKind::Authored, entry).IsValid());
            Actors.push_back(actor);
        }
    }

    void Input(std::vector<InputActionEdge> edges, bool held)
    {
        InputActionState& state = Entities.GetResource<InputActionState>();
        std::span<InputActionValue> values = state.BeginTick(Now);
        for (const InputActionEdge& edge : edges)
            (void)state.TickEdgeStorage().Append(edge);
        values[0].Flags = held ? InputActionFlags::Held : InputActionFlags::None;
    }

    World Entities;
    InputActionRegistry Actions;
    FixedSimulationLoop Clock{ kTickSeconds };
    std::unique_ptr<VerbDispatcher> Verbs;
    std::unique_ptr<AuthoredQueryDispatcher> Queries;
    std::unique_ptr<EngineVocabularyBindings> Bindings;
    AbilityHost Host;
    AbilitySettings Settings;
    std::unique_ptr<AbilityPresentationSystem> Presenter;
    std::vector<EntityId> Actors;
    std::uint64_t Now = 0;
    bool Held = false;
};

struct TickCost
{
    double Pass = 0.0;
    double Presentation = 0.0;
};

TickCost MedianTickMs(Crowd& crowd, bool firing, int reps)
{
    std::vector<double> pass;
    std::vector<double> presentation;
    for (int tick = 0; tick < 60 + reps; ++tick, ++crowd.Now)
    {
        crowd.Input(firing && !std::exchange(crowd.Held, firing)
                        ? std::vector<InputActionEdge>{ { 0, InputEdgeKind::Press } }
                        : std::vector<InputActionEdge>{},
                    firing);
        AdvanceActorTime(crowd.Entities, crowd.Now);
        const auto start = Bench::Clock::now();
        RunAbilityPass(crowd.Entities, crowd.Host, FixedSimTime{ .DeltaSeconds = kTickSeconds, .TickIndex = crowd.Now },
                       nullptr, crowd.Settings);
        const double passMs = Bench::MillisecondsSince(start);
        const auto presented = Bench::Clock::now();
        crowd.Presenter->Present(crowd.Entities, crowd.Now);
        const double presentMs = Bench::MillisecondsSince(presented);
        if (tick >= 60)
        {
            pass.push_back(passMs);
            presentation.push_back(presentMs);
        }
    }
    return { Bench::Median(pass), Bench::Median(presentation) };
}

TickCost MedianTickMs(std::size_t actors, bool firing, int reps, std::size_t grantsPerActor = 1)
{
    Crowd crowd(actors, grantsPerActor);
    return MedianTickMs(crowd, firing, reps);
}

// Every actor giving a cue at each of the same few, as many as a list holds, in every tick.
TickCost MedianSweepMs(std::size_t actors, int reps)
{
    Crowd crowd(actors, 1, kSweep);
    (void)MedianTickMs(crowd, true, 1);
    for (const EntityId actor : crowd.Actors)
    {
        AbilityRecordLocals& near = crowd.Entities.GetResource<AbilityActivations>().Locals(
            *std::as_const(crowd.Entities).TryGet<ActiveAbilities>(actor), 0);
        near.Values[0].Set = true;
        near.EntityCount = kAbilityEntityListCapacity;
        std::copy_n(crowd.Actors.begin(), kAbilityEntityListCapacity, near.Entities);
    }
    const TickCost cost = MedianTickMs(crowd, true, reps);
    EXPECT_GT(std::as_const(crowd.Entities).TryGet<AbilityCueLog>(crowd.Actors.back())->Overwritten, 0u);
    return cost;
}

// Lasting effects at equipment scale, as many granting as an actor has room for.
struct EffectLoad
{
    std::size_t Actors = 0;
    std::size_t PerActor = 0;
    std::size_t GrantsPerEffect = 0;
    // Grants the effects may give each actor beside the crowd's own.
    std::size_t GrantRoom = 15;
};

struct EffectCost
{
    double Pass = 0.0;
    double Resolve = 0.0;
    double RemoveOwned = 0.0;
};

EffectCost MedianEffectCostMs(const EffectLoad& load, int reps)
{
    Crowd crowd(load.Actors);
    World& world = crowd.Entities;
    const AttributeId armor = world.GetResource<AttributeRegistry>().RegisterAttribute("Armor", 0.0f, 1.0e6f, 0.0f);
    EffectDefinition modifier{};
    modifier.Duration = EffectDuration::Infinite;
    modifier.Modifiers = { { armor, ModifierOp::Add, 1.0f } };
    EffectRegistry& effects = world.GetResource<EffectRegistry>();
    const EffectId plain = effects.Define("asset://bench/armor.sdata", modifier);
    const EffectId granting = effects.Define("asset://bench/armor_granting.sdata", modifier);
    std::vector<AbilityGrantDeclaration> granted;
    for (std::size_t g = 0; g < load.GrantsPerEffect; ++g)
        granted.push_back({ .Key = std::format("g{}", g), .Ability = "asset://bench/automatic.sdata", .Override = {} });
    DeclareEffectGrants(world, granting, granted);
    const std::size_t grantingPerActor =
        load.GrantsPerEffect == 0 ? 0 : std::min(load.PerActor, load.GrantRoom / load.GrantsPerEffect);
    const auto effectFor = [&](std::size_t index) { return index < grantingPerActor ? granting : plain; };

    const FixedSimTime applied{ .DeltaSeconds = kTickSeconds, .TickIndex = crowd.Now };
    for (const EntityId actor : crowd.Actors)
    {
        world.AddComponent<AttributeSet>(actor);
        (void)world.TryGet<AttributeSet>(actor)->Add(armor, 0.0f);
        for (std::size_t e = 0; e < load.PerActor; ++e)
            (void)ApplyEffect(world, actor, effectFor(e), applied, LeaseOwner{ actor, e });
    }

    std::vector<double> pass;
    std::vector<double> resolve;
    for (int tick = 0; tick < 60 + reps; ++tick, ++crowd.Now)
    {
        crowd.Input({}, false);
        AdvanceActorTime(world, crowd.Now);
        auto start = Bench::Clock::now();
        RunAbilityPass(world, crowd.Host, FixedSimTime{ .DeltaSeconds = kTickSeconds, .TickIndex = crowd.Now }, nullptr,
                       crowd.Settings);
        const double passMs = Bench::MillisecondsSince(start);
        start = Bench::Clock::now();
        ResolveAttributesWithEffects(world);
        const double resolveMs = Bench::MillisecondsSince(start);
        if (tick >= 60)
        {
            pass.push_back(passMs);
            resolve.push_back(resolveMs);
        }
    }

    std::vector<double> removal;
    const EntityId first = crowd.Actors.front();
    for (int rep = 0; rep < reps; ++rep)
    {
        const auto start = Bench::Clock::now();
        (void)RemoveEffectsOwnedBy(world, LeaseOwner{ first, 0 });
        removal.push_back(Bench::MillisecondsSince(start));
        (void)ApplyEffect(world, first, effectFor(0), applied, LeaseOwner{ first, 0 });
    }
    return { Bench::Median(pass), Bench::Median(resolve), Bench::Median(removal) };
}

void MeasureEffectScale()
{
    for (const std::size_t actors : { std::size_t{ 100 }, std::size_t{ 256 } })
        for (const std::size_t perActor : { std::size_t{ 6 }, std::size_t{ 20 } })
            for (const std::size_t grants : { std::size_t{ 0 }, std::size_t{ 1 }, std::size_t{ 4 } })
            {
                const EffectCost cost = MedianEffectCostMs({ actors, perActor, grants }, Reps(240));
                const std::string scenario =
                    std::format("actors_{}.effects_{}.grants_{}", actors, actors * perActor, grants);
                Recorder.Record("effects.pass." + scenario, "ms", cost.Pass);
                Recorder.Record("effects.resolve." + scenario, "ms", cost.Resolve);
                Recorder.Record("effects.remove_owned." + scenario, "ms", cost.RemoveOwned);
            }
    // Every actor holding all it can: twenty-one effects of three grants beside its own.
    const EffectCost full = MedianEffectCostMs({ 256, 21, 3, kAbilityGrantCapacity - 1 }, Reps(240));
    Recorder.Record("effects.pass.actors_256.effects_5376.grants_3.full", "ms", full.Pass);
}

void MeasureFootprint()
{
    Recorder.Record("ability.bytes.grants", "bytes", sizeof(AbilityGrants));
    Recorder.Record("ability.bytes.active", "bytes", sizeof(ActiveAbilities));
    Recorder.Record("ability.bytes.activation", "bytes", sizeof(AbilityActivation));
    Recorder.Record("ability.bytes.cue_log", "bytes", sizeof(AbilityCueLog));
    Recorder.Record("ability.bytes.predicted_cues", "bytes", sizeof(AbilityPredictedCues));
    Recorder.Record("ability.bytes.presentation", "bytes", sizeof(AbilityPresentationState));
    Recorder.Record("ability.bytes.actor_time", "bytes", sizeof(ActorTime));
    Recorder.Record("ability.bytes.actor", "bytes",
                    sizeof(AbilityGrants) + sizeof(ActiveAbilities) + sizeof(AbilityCueLog)
                        + sizeof(AbilityPredictedCues) + sizeof(AbilityPresentationState) + sizeof(ActorTime));
}

struct GrantLoad
{
    std::size_t Actors = 0;
    std::size_t Grants = 0;
};

void MeasureGrantScale()
{
    for (const GrantLoad load : { GrantLoad{ 1000, 1 }, GrantLoad{ 1000, 4 }, GrantLoad{ 256, 14 }, GrantLoad{ 16, 16 },
                                 GrantLoad{ 16, 64 }, GrantLoad{ 256, 64 } })
    {
        const TickCost idle = MedianTickMs(load.Actors, false, Reps(240), load.Grants);
        const TickCost firing = MedianTickMs(load.Actors, true, Reps(240), load.Grants);
        const std::string scenario = std::format("actors_{}.grants_{}", load.Actors, load.Grants);
        Recorder.Record("ability.pass." + scenario + ".idle", "ms", idle.Pass);
        Recorder.Record("ability.pass." + scenario + ".firing", "ms", firing.Pass);
    }
}

void MeasureTicks()
{
    for (const std::size_t actors : { std::size_t{ 16 }, std::size_t{ 64 }, std::size_t{ 256 } })
    {
        const TickCost idle = MedianTickMs(actors, false, Reps(240));
        const TickCost firing = MedianTickMs(actors, true, Reps(240));
        Recorder.Record(std::format("ability.pass.actors_{}.idle", actors), "ms", idle.Pass);
        Recorder.Record(std::format("ability.pass.actors_{}.firing", actors), "ms", firing.Pass);
        Recorder.Record(std::format("ability.present.actors_{}.firing", actors), "ms", firing.Presentation);
        const TickCost sweeping = MedianSweepMs(actors, Reps(240));
        Recorder.Record(std::format("ability.pass.actors_{}.sweeping", actors), "ms", sweeping.Pass);
        Recorder.Record(std::format("ability.present.actors_{}.sweeping", actors), "ms", sweeping.Presentation);
    }
}
}

TEST(AbilityBench, Generate)
{
    const char* out = std::getenv("SENCHA_ABILITY_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_ABILITY_BENCH_OUT to record the ability bench (use scripts/bench_abilities.sh)";
    const std::filesystem::path json(out);
    if (json.has_parent_path())
        std::filesystem::create_directories(json.parent_path());

    Recorder.Clear();
    MeasureFootprint();
    MeasureTicks();
    MeasureGrantScale();
    MeasureEffectScale();

    ASSERT_TRUE(Recorder.WriteJson(json)) << "cannot write " << json.generic_string();
    std::filesystem::path csv = json;
    csv.replace_extension(".csv");
    ASSERT_TRUE(Recorder.WriteCsv(csv)) << "cannot write " << csv.generic_string();
}
