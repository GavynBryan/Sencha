#include "rehearsal/RehearsalStage.h"

#include "json/JsonObjectEdit.h"
#include "logic/LogicStepWords.h"
#include "vocabulary/AuthoredValueRows.h"
#include "vocabulary/AuthoredWords.h"

#include <app/EngineVocabularyBindings.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredDataRead.h>
#include <authored/AuthoredParameters.h>
#include <authored/WorldVocabulary.h>
#include <core/json/JsonWholeNumber.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/VerbSequence.h>
#include <logic/VerbSequenceCompiler.h>
#include <logic/graph/LogicGraph.h>
#include <logic/graph/LogicGraphRecording.h>
#include <logic/graph/LogicGraphSystem.h>
#include <recording/PlayRecordingSources.h>
#include <world/EntityDestruction.h>
#include <world/identity/PersistentEntityIndex.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <utility>

namespace
{
std::string FirstOf(const std::vector<std::string>& problems)
{
    return problems.empty() ? "it cannot be read" : problems.front();
}

std::string FirstErrorOf(const LogHistory& log)
{
    const std::vector<LogHistory::Entry> entries = log.Since(0);
    const auto error = std::ranges::find(entries, LogLevel::Error, &LogHistory::Entry::Level);
    return error != entries.end() ? error->Message : "the graph does not compile";
}
} // namespace

RehearsalStage::RehearsalStage(RuntimeAssets& assets, const std::function<void(World&)>& vocabulary,
                               const RehearsalScript& script)
    : Assets(assets)
    , Logged(Logging.AddSink<LogHistory>())
    , Preview(assets, vocabulary, script.TickRate)
    , Cast(Preview.Entities())
    , Environment(LogicStepEnvironmentOf(Preview.Entities(), &assets.Registry, &assets.DataAssets))
    , Values(Preview.Entities(), Environment, Cast)
    , GraphVerbs(*FindVerbRegistry(Preview.Entities()))
    , GraphQueries(*FindAuthoredQueryRegistry(Preview.Entities()))
    , Events(*FindAuthoredEventRegistry(Preview.Entities()), Logging.GetLogger<AuthoredEventDispatcher>())
    , StoodInVerbs(std::make_unique<RehearsedVerbs>(Cast, Values, GraphVerbs))
    , StoodInQueries(std::make_unique<RehearsedQueries>(Cast, GraphQueries))
    , Recorder(1.0 / script.TickRate)
{
    World& world = Preview.Entities();
    const PersistentEntityIndex& identities = world.EnsureResource<PersistentEntityIndex>();
    for (VerbDispatcher* verbs : { &GraphVerbs, &Preview.Verbs() })
    {
        verbs->SetEntityIndex(&identities);
        verbs->SetWorld(&world);
        verbs->SetDataAssets(&assets.DataAssets);
    }
    (void)Preview.BindEngineOperations();
    Graphs = &RegisterLogicGraphSystem(Preview.Systems(), world,
                                       { .Clock = Preview.Clock(), .Verbs = GraphVerbs, .Events = Events,
                                         .Queries = &GraphQueries, .Assets = &assets.Registry,
                                         .DataAssets = &assets.DataAssets },
                                       Console, Logging);
    Preview.Systems().Init();
    PlaceGraph(script);
}

RehearsalStage::~RehearsalStage()
{
    // Its graphs let go of what they hold while the dispatchers are there.
    Preview.Systems().Shutdown();
}

EntityId RehearsalStage::MakeStandIn(std::string_view label, std::span<const std::string> components)
{
    const EntityId entity = Cast.Make(label);
    for (const std::string& component : components)
        if (!Cast.Give(entity, component))
            WhyNot = std::format("'{}' cannot be given '{}': there is no such component", label, component);
    return entity;
}

void RehearsalStage::PlaceGraph(const RehearsalScript& script)
{
    World& world = Preview.Entities();
    const DataAssetHandle handle = Assets.DataAssets.Find(script.Graph);
    const LogicGraphAsset* asset = Assets.DataAssets.TryGet<LogicGraphAsset>(handle, kLogicGraphType);
    if (asset == nullptr)
    {
        WhyNot = std::format("'{}' cannot be run as it stands", script.Graph);
        return;
    }
    Desc = asset->Graph;
    Self = MakeStandIn(kRehearsedSelf, script.OwnComponents);
    std::vector<EntitySlot> slots;
    for (const LogicSlot& slot : asset->Graph->Slots)
    {
        EntitySlot& filled = slots.emplace_back(EntitySlot{ .Key = slot.Key, .Entities = {} });
        const std::uint32_t count = RehearsedCountOf(slot, script);
        const auto given = script.Components.find(slot.Key);
        const std::span<const std::string> components =
            given != script.Components.end() ? std::span<const std::string>(given->second) : std::span<const std::string>();
        for (std::uint32_t number = 1; number <= count; ++number)
        {
            const std::string label = slot.Most ? std::format("{} {}", slot.Key, number) : slot.Key;
            const EntityId entity = MakeStandIn(label, components);
            // One that nothing knows is the graph's own mistake, which its compile tells.
            (void)Cast.Give(entity, slot.Component);
            filled.Entities.push_back(PersistableRefOf(world, entity));
        }
    }
    SetEntitySlots(world, Self, slots);
    world.AddComponent<LogicGraph>(Self, LogicGraph{ .Graph = handle, .Settings = {} });
    std::vector<AuthoredParameterValue> settings;
    if (!script.Settings.IsNull() && !CheckAndReadAuthoredData(script.Settings, settings, WhyNot, "settings"))
        return;
    SetLogicGraphSettings(world, Self, settings);
}

void RehearsalStage::Run(std::uint64_t tick, std::span<const RehearsalAct> acts)
{
    World& world = Preview.Entities();
    Preview.AdvanceTo(tick);
    for (const RehearsalAct& act : acts)
        Do(act, tick);
    GraphVerbs.ReleaseAbandoned(world, tick);
    Preview.RunLogic(tick);
    DestroyRequestedEntities(world);
    for (const PlayRecordingSource& source : PlayRecordingSourcesOf(world).All())
        source.Write(world, Recorder);
    RecordWhatWasAsked(tick);
    Recorder.Reach(tick);
    Recorded.Read(Recorder.Take());
    const LogicGraphRun* run = Self.IsValid() ? Graphs->RunOf(Self) : nullptr;
    if (WhyNot.empty() && world.IsAlive(Self) && (run == nullptr || run->Graph == nullptr))
        WhyNot = FirstErrorOf(Logged);
}

void RehearsalStage::RecordWhatWasAsked(std::uint64_t tick)
{
    for (const RehearsedCall& call : StoodInVerbs->TakeAsked())
    {
        const std::uint32_t lane = Recorder.Lane(std::string(kRehearsedVerbLane), [] {
            return PlayLane{ .Kind = std::string(kRehearsedVerbLane), .Entity = "the graph", .Asset = {} };
        });
        Recorder.Add({ .Tick = tick, .Lane = lane, .Did = "asked", .Says = std::format("asked for {}", call.Text()),
                       .More = { { std::string(kRehearsedVerbOf), JsonValue(call.Name) },
                                 { std::string(kRehearsedVerbGiven), JsonValue(call.Given.value_or("")) } } });
    }
}

void RehearsalStage::Do(const RehearsalAct& act, std::uint64_t tick)
{
    // Before it is done: it may be the end of who it is about.
    const std::string says = SentenceOf(act);
    std::string problem;
    switch (act.Kind)
    {
    case RehearsalActKind::Does: problem = CarryOut(act.With, tick); break;
    case RehearsalActKind::Answers: problem = DecideAnswer(act); break;
    case RehearsalActKind::Gives:
    case RehearsalActKind::Refuses:
    case RehearsalActKind::Accepts:
    case RehearsalActKind::Completes:
    case RehearsalActKind::Fails: problem = ActOnVerb(act); break;
    }
    const std::uint32_t lane = Recorder.Lane(std::string(kRehearsalLane), [] {
        return PlayLane{ .Kind = std::string(kRehearsalLane), .Entity = "you", .Asset = {} };
    });
    PlayRecord did{ .Tick = tick, .Lane = lane, .Did = std::string(FindEnumValue(act.Kind)->Name), .Says = says };
    if (!problem.empty())
    {
        did.Says += std::format(": {}", problem);
        did.More.emplace_back(LogicGraphRecordMember::kFailed, JsonValue(true));
    }
    Recorder.Add(did);
}

std::string RehearsalStage::SentenceOf(const RehearsalAct& act) const
{
    const AuthoringNames names = Names();
    const AuthoredWording wording{ .Names = names };
    if (act.Kind == RehearsalActKind::Does)
        return LogicStepSentence(act.With, wording);
    const std::string call = act.Call().Text();
    const std::string_view did = FindEnumValue(act.Kind)->Name;
    if (act.Kind == RehearsalActKind::Refuses)
        return std::format("{} {}: {}", call, did, act.With.IsString() ? act.With.AsString() : "for no reason");
    if (act.Kind == RehearsalActKind::Answers || act.Kind == RehearsalActKind::Gives)
        return std::format("{} {} {}", call, did, act.With.IsNull() ? "nothing in particular" : WordsForValue(wording, act.With));
    return std::format("{} {}", call, did);
}

std::string RehearsalStage::CarryOut(const JsonValue& command, std::uint64_t tick)
{
    const World& world = Preview.Entities();
    VerbSequenceDesc desc;
    std::vector<AssetRef> dependencies;
    std::vector<std::string> problems;
    const JsonValue sequence(JsonValue::Object{ { "commands", JsonValue(JsonValue::Array{ command }) } });
    if (!ReadVerbSequence(sequence, desc, dependencies, problems))
        return FirstOf(problems);
    constexpr std::array<SequencePort, 1> kPorts{ { { .Name = kRehearsedSelf } } };
    const std::array self{ AuthoredValue::Entity(Self) };
    CompiledVerbSequence compiled;
    CompileVerbSequence(desc, { .Steps = Environment, .Ports = kPorts }, compiled, problems);
    if (!problems.empty())
        return problems.front();
    const SequenceOutcome outcome = Commands.Run(compiled, { .Entities = world,
                                                             .Verbs = Preview.Verbs(),
                                                             .Events = &Events,
                                                             .Queries = &GraphQueries,
                                                             .Tags = world.TryGetResource<GameplayTagRegistry>(),
                                                             .Ports = self,
                                                             .Slots = Cast.All(),
                                                             .Source = { .Producer = Self, .Tick = tick } });
    return outcome.Commands.Failed == 0 ? std::string()
                                        : DescribeVerbAnswer(GraphVerbs.Registry(), outcome.Commands.FirstFailedVerb,
                                                             outcome.Commands.FirstFailure);
}

std::string RehearsalStage::DecideAnswer(const RehearsalAct& act)
{
    const AuthoredQueryRegistry& queries = GraphQueries.Registry();
    const AuthoredQueryDefinition* query = queries.Get(queries.Find(act.Of));
    return query != nullptr ? DecideValue(StoodInQueries->Answers, act, query->Result) : "there is no such query";
}

std::string RehearsalStage::DecideValue(DecisionsByCall<RehearsedAnswer>& answers, const RehearsalAct& act,
                                        const DataFieldSchema& field)
{
    if (act.With.IsNull())
    {
        answers.Forget(act.Call());
        return {};
    }
    std::vector<std::string> problems;
    std::optional<AuthoredValue> value = Values.Read(act.With, field, problems);
    if (!value)
        return FirstOf(problems);
    answers.Decide(act.Call(), { .Value = std::move(*value), .Written = act.With });
    return {};
}

std::string RehearsalStage::ActOnVerb(const RehearsalAct& act)
{
    const VerbRegistry& verbs = GraphVerbs.Registry();
    const VerbDefinition* verb = verbs.Get(verbs.Find(act.Of));
    if (verb == nullptr)
        return "there is no such verb";
    switch (act.Kind)
    {
    case RehearsalActKind::Accepts: StoodInVerbs->Refusals.Decide(act.Call(), std::nullopt); return {};
    case RehearsalActKind::Refuses: return DecideRefusal(act, *verb);
    case RehearsalActKind::Gives:
        return verb->Result ? DecideValue(StoodInVerbs->Results, act, *verb->Result) : "it answers nothing";
    default: return SettleHold(act, *verb);
    }
}

std::string RehearsalStage::DecideRefusal(const RehearsalAct& act, const VerbDefinition& verb)
{
    const std::string reason = act.With.IsString() ? act.With.AsString() : std::string();
    const auto known = std::ranges::find(verb.Refusals, reason, &VerbRefusalReason::Name);
    if (known == verb.Refusals.end())
        return std::format("'{}' is no reason it refuses for", reason);
    StoodInVerbs->Refusals.Decide(act.Call(), known->Code);
    return {};
}

std::string RehearsalStage::SettleHold(const RehearsalAct& act, const VerbDefinition& verb)
{
    if (!verb.Completes)
        return "what it holds is only ever let go";
    const LeaseStanding stands =
        act.Kind == RehearsalActKind::Completes ? LeaseStanding::Completed : LeaseStanding::Failed;
    return StoodInVerbs->Settle(act.Call(), JsonWholeNumber<std::uint32_t>(act.With), stands)
        ? ""
        : "it holds nothing now";
}

AuthoringNames RehearsalStage::Names() const
{
    return AuthoringNamesOf(Preview.Entities(), VerbSequenceNames({}, Cast.Labels()));
}

std::vector<JsonValue> RehearsalStage::CouldHappen()
{
    std::vector<JsonValue> commands;
    const AuthoringNames names = Names();
    for (const LogicGraphListening& listening : Graphs->EventsListenedForBy(Self))
        if (std::optional<JsonValue> command = AnnouncementOf(listening, names))
            commands.push_back(std::move(*command));
    return commands;
}

std::optional<JsonValue> RehearsalStage::AnnouncementOf(const LogicGraphListening& listening,
                                                        const AuthoringNames& names) const
{
    const AuthoredEventDefinition* event = names.Events->Get(listening.Event);
    const std::optional<JsonValue> at =
        Values.Written(AuthoredValue::Entity(listening.Anywhere ? Self : listening.At));
    if (event == nullptr || !at)
        return std::nullopt;
    JsonValue with = StartingAuthoredFields(event->Payload, names);
    for (std::size_t i = 0; i < std::min(listening.With.size(), event->Payload.Children.size()); ++i)
        if (std::optional<JsonValue> asked = Values.Written(listening.With[i]))
            SetMember(with, event->Payload.Children[i].Key, std::move(*asked));
    return JsonValue(JsonValue::Object{ { "announce", JsonValue(event->Name) }, { "at", *at }, { "with", std::move(with) } });
}

std::vector<std::string> RehearsalStage::Waits()
{
    std::vector<std::string> lines = Graphs->DescribeWaiting(Self);
    // The first says which entity runs which graph.
    if (!lines.empty())
        lines.erase(lines.begin());
    return lines;
}
