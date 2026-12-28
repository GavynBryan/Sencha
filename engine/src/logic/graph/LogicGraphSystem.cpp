#include <logic/graph/LogicGraphSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <core/console/LimitCVars.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/CommandOrder.h>
#include <logic/EntitySlots.h>
#include <logic/ResponsesSystem.h>
#include <logic/graph/LogicGraphRecording.h>
#include <logic/graph/LogicGraphWaiting.h>
#include <recording/PlayRecordingSources.h>
#include <recording/PlayRecordingWriter.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>
#include <format>
#include <tuple>
#include <utility>

LogicGraphSystem::LogicGraphSystem(World& world, const Services& services, Logger& log)
    : Entities(world)
    , Host(services)
    , Log(log)
    , Progress(LogicGraphProgressOf(world))
{
    Progress.Tick = static_cast<std::int64_t>(Host.Clock.GetTickIndex()) - 1;
    Receiving = Host.Events.Receive<&LogicGraphSystem::Take, &LogicGraphSystem::Judge>(*this);
}

void LogicGraphSystem::Order(SystemOrder& order)
{
    order.AfterIfPresent<ResponsesSystem>();
    OrderBeforeCommandsAreApplied(order);
}

const LogicGraphRun* LogicGraphSystem::RunOf(EntityId entity) const
{
    const auto found = ByEntity.find(entity);
    return found != ByEntity.end() ? &found->second->Run : nullptr;
}

LogicGraphHost LogicGraphSystem::HostAt(std::uint64_t tick, double seconds)
{
    return { .Entities = Entities,
             .Verbs = Host.Verbs,
             .Events = Host.Events,
             .Queries = Host.Queries,
             .Tags = Entities.TryGetResource<GameplayTagRegistry>(),
             .Tick = tick,
             .TickSeconds = seconds };
}

LogicGraphStore::Host LogicGraphSystem::StoreHost() const
{
    return { .Entities = Entities, .Assets = Host.Assets, .DataAssets = Host.DataAssets };
}

void LogicGraphSystem::CollectListeners(const AuthoredEventAddress& at, PersistentEntityId source,
                                        std::vector<Placed*>& out)
{
    Holders.clear();
    Holders.push_back(at.Source);
    EntitySlotStoreOf(Entities).CollectHolders(at.Source, source, Holders);
    out.clear();
    for (const EntityId holder : Holders)
        if (const auto found = ByEntity.find(holder); found != ByEntity.end())
            out.push_back(found->second);
    if (const auto found = Elsewhere.find(at.Event); found != Elsewhere.end())
        out.insert(out.end(), found->second.begin(), found->second.end());
    std::ranges::sort(out, {}, [](const Placed* placed) { return placed->Run.Self; });
    out.erase(std::ranges::unique(out).begin(), out.end());
}

void LogicGraphSystem::Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt)
{
    if ((Graphs.empty() && Progress.Loaded.empty()) || !IsSimulationAuthority(Entities))
        return;
    const PersistentEntityId source = PersistableRefOf(Entities, announcement.At().Source).Target;
    KeepForLoaded(announcement, source, receipt);
    CollectListeners(announcement.At(), source, Listening);
    for (Placed* placed : Listening)
        Offer(*placed, announcement, source, receipt);
}

bool LogicGraphSystem::CanHear(EntityId entity) const
{
    return Entities.IsAlive(entity) && !Dormant.Contains(Entities.GetEntityPartition(entity));
}

bool LogicGraphSystem::Keep(std::vector<LogicHeardEvent>& events, AuthoredAnnouncement& announcement,
                            PersistentEntityId source, AuthoredEventReceipt& receipt)
{
    if (events.size() >= EventCapacity)
    {
        ++Counts.EventsRefused;
        ++receipt.NoRoom;
        return false;
    }
    HeldOccurrence occurrence = announcement.Hold();
    if (!occurrence)
        return false;
    events.push_back(LogicHeardEvent{
        .Occurrence = std::move(occurrence),
        .SourceIdentity = source,
        .Tick = static_cast<std::int64_t>(announcement.HappenedAt().value_or(Host.Clock.GetTickIndex())),
        .Serial = 0,
    });
    return true;
}

bool LogicGraphSystem::HasNothingToRun(EntityId entity) const
{
    const auto found = ByEntity.find(entity);
    return found != ByEntity.end() && found->second->Run.Graph == nullptr
        && (found->second->Stored == nullptr || found->second->Revision == found->second->Stored->Revision);
}

// Whether one listens is known once it has its compiled form, in its first tick.
void LogicGraphSystem::KeepForLoaded(AuthoredAnnouncement& announcement, PersistentEntityId source,
                                     AuthoredEventReceipt& receipt)
{
    for (auto& [entity, loaded] : Progress.Loaded)
        if (!loaded.Ended && CanHear(entity) && !HasNothingToRun(entity)
            && Keep(loaded.Events, announcement, source, receipt))
            loaded.Events.back().Tick -= Progress.Tick;
}

bool LogicGraphSystem::HearsNow(const LogicGraphRun& run, AuthoredEventId event) const
{
    return run.Graph != nullptr && !run.HasEnded() && run.Graph->FindHears(event) != nullptr && CanHear(run.Self);
}

void LogicGraphSystem::Offer(Placed& placed, AuthoredAnnouncement& announcement, PersistentEntityId source,
                             AuthoredEventReceipt& receipt)
{
    LogicGraphRun& run = placed.Run;
    if (!HearsNow(run, announcement.At().Event) || Progress.Loaded.contains(run.Self))
        return;
    if (!Keep(run.Inbox, announcement, source, receipt))
        return;
    LogicHeardEvent& heard = run.Inbox.back();
    heard.Serial = ++run.NextSerial;
    if (LogicGraphWouldAct(run, heard, HostAt(Host.Clock.GetTickIndex(), 0.0), Judging))
        ++receipt.Admitted;
}

// Whoever only follows is told what a graph's slots hold, and its own EntitySlots may not say the same.
void LogicGraphSystem::CollectAsked(const AuthoredEventAddress& at, PersistentEntityId source)
{
    if (!Following)
        return CollectListeners(at, source, Asked);
    Asked.clear();
    for (const std::unique_ptr<Placed>& placed : Graphs)
        Asked.push_back(placed.get());
}

void LogicGraphSystem::Judge(AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer)
{
    if (Graphs.empty())
        return;
    const PersistentEntityId source = PersistableRefOf(Entities, announcement.At().Source).Target;
    CollectAsked(announcement.At(), source);
    for (Placed* placed : Asked)
    {
        if (!HearsNow(placed->Run, announcement.At().Event))
            continue;
        const HeldOccurrence occurrence = announcement.Hold();
        if (!occurrence)
            return;
        const LogicHeardEvent asked{ .Occurrence = occurrence,
                                     .SourceIdentity = source,
                                     .Tick = static_cast<std::int64_t>(Host.Clock.GetTickIndex()),
                                     .Serial = placed->Run.NextSerial + 1 };
        JudgeRun(*placed, asked, answer);
    }
}

void LogicGraphSystem::JudgeRun(Placed& placed, const LogicHeardEvent& asked, AuthoredEventAvailability& answer)
{
    const LogicGraphHost host = HostAt(asked.Tick, 0.0);
    const ConditionAnswer listens = LogicGraphListensFor(placed.Run, asked, host, Judging);
    if (listens == ConditionAnswer::No)
        return;
    if (Following && (placed.ToldBy == 0 || !placed.Run.Untold.empty()))
        answer.RuntimeStateKnown = false;
    if (LogicGraphWouldAct(placed.Run, asked, host, Judging))
        answer.Readiness = AuthoredEventReadiness::Available;
    else if (listens == ConditionAnswer::Yes)
        answer.Readiness = std::max(answer.Readiness, AuthoredEventReadiness::Blocked);
}

void LogicGraphSystem::Place(EntityId entity, const LogicGraph& graph)
{
    const PersistentEntityId identity = PersistableRefOf(Entities, entity).Target;
    Placed& placed = *Graphs.emplace_back(std::make_unique<Placed>(entity, identity));
    placed.Asset = graph.Graph;
    placed.Settings = graph.Settings;
    placed.Seed = identity.IsValid() ? identity.Value : ++Unnamed;
    // So that no two graphs an entity has in turn are ever at the same count.
    placed.Run.Changes = ++Placements << 32;
    if (Host.DataAssets != nullptr && graph.Graph.IsValid())
        placed.Stored =
            Store.Use(Host.DataAssets->GetName(graph.Graph), LogicGraphSettingsOf(Entities, graph), StoreHost());
    ByEntity[entity] = &placed;
}

void LogicGraphSystem::MatchPlacements(const LogicGraphHost& host)
{
    LogicGraphPlacements& placements = LogicGraphPlacementsOf(Entities);
    placements.Settings.DropUnreferenced();
    if (placements.Changes == PlacementsSeen)
        return;
    PlacementsSeen = placements.Changes;
    for (const std::unique_ptr<Placed>& placed : Graphs)
        placed->Still = false;
    std::vector<std::pair<EntityId, LogicGraph>> added;
    std::as_const(Entities).ForEachComponent<LogicGraph>([&](EntityId entity, const LogicGraph& graph) {
        const auto found = ByEntity.find(entity);
        if (found != ByEntity.end() && found->second->Asset == graph.Graph && found->second->Settings == graph.Settings
            && !Progress.Loaded.contains(entity))
            found->second->Still = true;
        else
            added.emplace_back(entity, graph);
    });
    for (const std::unique_ptr<Placed>& placed : Graphs)
        if (!placed->Still)
        {
            StopRun(*placed, host);
            KeepRecords();
            ByEntity.erase(placed->Run.Self);
        }
    std::erase_if(Graphs, [](const std::unique_ptr<Placed>& placed) { return !placed->Still; });
    std::ranges::sort(added, {}, &std::pair<EntityId, LogicGraph>::first);
    for (const auto& [entity, graph] : added)
        Place(entity, graph);
    LastTold = 0;
    Progress.Running.clear();
    Progress.Verbs = &host.Verbs;
    for (const std::unique_ptr<Placed>& placed : Graphs)
    {
        placed->Run.Identity = PersistableRefOf(Entities, placed->Run.Self).Target;
        // A machine that follows has nothing of its own to save.
        if (!Following)
            Progress.Running[placed->Run.Self] = &placed->Run;
    }
    std::ranges::sort(Graphs, {}, [](const std::unique_ptr<Placed>& placed) {
        return std::tuple(!placed->Run.Identity.IsValid(), placed->Run.Identity, placed->Run.Self);
    });
    IndexListeners();
}

void LogicGraphSystem::IndexListeners()
{
    Elsewhere.clear();
    for (const std::unique_ptr<Placed>& placed : Graphs)
    {
        if (placed->Run.Graph == nullptr)
            continue;
        for (const LogicGraphHears& hears : placed->Run.Graph->Hears)
            if (hears.Elsewhere)
                Elsewhere[hears.Event].push_back(placed.get());
    }
}

namespace
{
// The end of each graph that a step of `run` runs, for those that do not come back with it.
std::vector<LogicGraphRecord> EndsOfGraphsRunIn(const LogicGraphRun& run, const LogicGraphHost& host)
{
    std::vector<LogicGraphRecord> ends;
    for (std::uint16_t part = 1; run.Graph != nullptr && part < run.Parts.size(); ++part)
        if (run.Parts[part].Is == LogicPartRun::Status::Running)
            ends.push_back({ .Tick = host.Tick, .Self = run.Self, .Graph = run.Graph, .Did = LogicGraphDid::Stopped,
                             .Part = part, .Instance = run.Parts[part].Instance,
                             .Stopped = LogicFlowStopped::GraphStopped });
    return ends;
}

// Whether both are about what the same step ran, in one compile of a graph and the next.
bool AreOfTheSameRun(const LogicGraphRecord& before, const LogicGraphRecord& after)
{
    const CompiledLogicGraphPart& was = before.Graph->Parts[before.Part];
    const CompiledLogicGraphPart& is = after.Graph->Parts[after.Part];
    return is.RunBy != kNoLogicStep && was.Asset == is.Asset && before.Instance == after.Instance
        && before.Graph->Table.Steps[was.RunBy].Key == after.Graph->Table.Steps[is.RunBy].Key;
}
} // namespace

void LogicGraphSystem::TakeCompile(Placed& placed, const LogicGraphHost& host)
{
    LogicGraphRun& run = placed.Run;
    ++run.Changes;
    if (Following)
    {
        placed.Unreadable = false;
        LastTold = 0;
        return ForgetTold(placed);
    }
    LogicGraphSnapshot was;
    if (const auto loaded = Progress.Loaded.find(run.Self); loaded != Progress.Loaded.end())
        was = std::move(Progress.Loaded.extract(loaded).mapped());
    else
        was = SnapshotOf(run, host.Now() - 1, Entities, host.Verbs);
    std::vector<LogicGraphRecord> ends = EndsOfGraphsRunIn(run, host);
    ResetLogicGraphRun(run, placed.Stored->Graph, placed.Seed);
    Restarts.clear();
    GoOnFromSnapshot(run, was, host, Scratch, Restarts);
    std::erase_if(ends, [&](const LogicGraphRecord& end) {
        return std::ranges::any_of(Scratch.Records, [&](const LogicGraphRecord& record) {
            return record.Did == LogicGraphDid::CameBack && AreOfTheSameRun(end, record);
        });
    });
    // They ended before anything that began since.
    Scratch.Records.insert(Scratch.Records.begin(), ends.begin(), ends.end());
    for (const std::string& restart : Restarts)
        Log.Info("logic graph '{}' on {}: {}", placed.Stored->Path, EntityNameForLog(Entities, run.Self), restart);
    KeepRecords();
}

// One that is asleep takes its compile as it wakes: until then it does nothing.
void LogicGraphSystem::TakeCompiles(const LogicGraphHost& host, const StoragePartitionSet& awake)
{
    Store.Refresh(StoreHost());
    for (const std::string& problem : Store.TakeProblems())
        Log.Error("logic graph {}", problem);
    bool changed = false;
    for (const std::unique_ptr<Placed>& placed : Graphs)
    {
        if (placed->Stored == nullptr || placed->Revision == placed->Stored->Revision
            || !Entities.IsAlive(placed->Run.Self) || !awake.Contains(Entities.GetEntityPartition(placed->Run.Self)))
            continue;
        placed->Revision = placed->Stored->Revision;
        changed = true;
        TakeCompile(*placed, host);
    }
    if (changed)
        IndexListeners();
}

void LogicGraphSystem::PutOff(Placed& placed, std::uint64_t tick)
{
    ++Counts.PutOff;
    if (placed.TurnDueSince != kNotPutOff)
        return;
    placed.TurnDueSince = tick;
    Did.Push({ .Tick = tick, .Self = placed.Run.Self, .Graph = placed.Run.Graph, .Did = LogicGraphDid::PutOff });
}

// Whoever has waited longest first, so that none waits for ever however many are placed before it.
void LogicGraphSystem::CollectTurns(const StoragePartitionSet& awake)
{
    Turns.clear();
    for (const std::unique_ptr<Placed>& placed : Graphs)
        if (placed->Run.Graph != nullptr && Entities.IsAlive(placed->Run.Self)
            && awake.Contains(Entities.GetEntityPartition(placed->Run.Self)))
            Turns.push_back(placed.get());
    if (std::ranges::any_of(Turns, [](const Placed* placed) { return placed->TurnDueSince != kNotPutOff; }))
        std::ranges::stable_sort(Turns, {}, &Placed::TurnDueSince);
}

void LogicGraphSystem::RunAll(const FixedLogicContext& ctx, const LogicGraphHost& host)
{
    CollectTurns(ctx.Partitions);
    for (Placed* placed : Turns)
        placed->Run.Arrived = placed->Run.Inbox.size();
    std::size_t spent = 0;
    for (Placed* placed : Turns)
    {
        if (spent >= StepBudget)
        {
            PutOff(*placed, host.Tick);
            continue;
        }
        placed->TurnDueSince = kNotPutOff;
        spent += TickLogicGraph(placed->Run, host, Scratch);
        KeepRecords();
    }
    Counts.Steps += spent;
}

void LogicGraphSystem::ReportFailure(const LogicGraphRecord& record)
{
    switch (Refusals.Ask({ record.Self.Index, record.Self.Generation, static_cast<std::uint64_t>(record.Did),
                           record.Step, record.Exit, static_cast<std::uint64_t>(record.Answer.Status),
                           record.Answer.Detail }))
    {
    case RefusalLog::Verdict::Known: return;
    case RefusalLog::Verdict::Full:
        Log.Warn("logic graphs: {} distinct failures were logged; further ones are kept in the history, not logged, "
                 "until a zone detaches",
                 RefusalLog::kKept);
        return;
    case RefusalLog::Verdict::New: break;
    }
    Log.Warn("logic graph on {}: {}", EntityNameForLog(Entities, record.Self),
             DescribeLogicGraphRecord(record, Host.Verbs.Registry()));
}

void LogicGraphSystem::KeepRecords()
{
    for (const LogicGraphRecord& record : Scratch.Records)
    {
        if ((record.Failed && !record.Already) || record.Did == LogicGraphDid::SlotEmpty
            || record.Did == LogicGraphDid::SlotOverfull)
            ReportFailure(record);
        Did.Push(record);
    }
    Scratch.Records.clear();
}

void LogicGraphSystem::WriteHistory(PlayRecordingWriter& out)
{
    const auto write = [&](const LogicGraphRecord& record) {
        WriteLogicGraphRecord(record, Entities, Host.Verbs.Registry(), out);
    };
    std::uint64_t& seen = out.SeenOf(std::string(kLogicGraphLane));
    const bool beginsLate = seen == 0 && !Following && Did.DroppedCount() > 0;
    out.AddLost(kLogicGraphLane, Did.ForEachSince(seen, write));
    if (!beginsLate)
        return;
    std::vector<LogicGraphRecord> standing;
    const LogicGraphHost host = HostAt(Host.Clock.GetTickIndex(), Host.Clock.GetFixedDt());
    for (const std::unique_ptr<Placed>& placed : Graphs)
        if (placed->Run.Graph != nullptr)
            RecordWhereLogicGraphIs(placed->Run, host, Scratch);
    standing.swap(Scratch.Records);
    std::ranges::for_each(standing, write);
}

void LogicGraphSystem::ReportLosses(std::uint64_t putOffBefore, std::uint64_t refusedBefore)
{
    if (Counts.PutOff != putOffBefore && !PutOffSince)
    {
        PutOffSince = putOffBefore;
        Log.Warn("logic graphs: more than {} steps in one tick; the graphs whose turn did not come run first in the "
                 "next (logic.graphs.step_budget)",
                 StepBudget);
    }
    else if (Counts.PutOff == putOffBefore && PutOffSince)
        Log.Info("logic graphs: every graph has its turn again; {} turns were put off",
                 Counts.PutOff - *std::exchange(PutOffSince, std::nullopt));
    if (Counts.EventsRefused != refusedBefore && !RefusedSince)
    {
        RefusedSince = refusedBefore;
        Log.Warn("logic graphs: a graph was told of more than {} events before it ran, and the rest were refused "
                 "(logic.graphs.event_capacity)",
                 EventCapacity);
    }
    else if (Counts.EventsRefused == refusedBefore && RefusedSince)
        Log.Info("logic graphs: there is room for events again; {} were refused",
                 Counts.EventsRefused - *std::exchange(RefusedSince, std::nullopt));
}

// One that is only followed holds nothing here.
void LogicGraphSystem::StopRun(Placed& placed, const LogicGraphHost& host)
{
    if (!Following)
        StopLogicGraph(placed.Run, host, Scratch);
}

void LogicGraphSystem::SettleRole(const LogicGraphHost& host)
{
    if (Following == !IsSimulationAuthority(Entities))
        return;
    StopAll(host);
    Following = !Following;
    // Every graph is found again.
    PlacementsSeen = 0;
}

void LogicGraphSystem::StopAll(const LogicGraphHost& host)
{
    for (const std::unique_ptr<Placed>& placed : Graphs)
        StopRun(*placed, host);
    KeepRecords();
    ByEntity.clear();
    Elsewhere.clear();
    Progress.Running.clear();
    Graphs.clear();
}

void LogicGraphSystem::FixedLogic(FixedLogicContext& ctx)
{
    const LogicGraphHost host = HostAt(ctx.Time.TickIndex, ctx.Time.DeltaSeconds);
    SettleRole(host);
    const std::uint64_t putOffBefore = Counts.PutOff;
    Progress.Tick = host.Now();
    if (Following)
        Progress.Loaded.clear();
    MatchPlacements(host);
    if (Graphs.empty())
        return;
    TakeCompiles(host, ctx.Partitions);
    if (Following)
        return;
    RunAll(ctx, host);
    ReportLosses(putOffBefore, std::exchange(RefusedAtLastTick, Counts.EventsRefused));
}

void LogicGraphSystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    if (std::ranges::any_of(ctx.Changes, [](const ZoneResidencyChange& change) {
            return change.Kind == ZoneResidencyChangeKind::Detaching;
        }))
        Refusals.Clear();
    Dormant.Apply(ctx.Changes);
}

void LogicGraphSystem::Shutdown()
{
    Receiving.Reset();
    PlayRecordingSourcesOf(Entities).Remove(std::string(kLogicGraphLane));
    ByEntity.clear();
    Elsewhere.clear();
    Progress.Running.clear();
    // What was announced to them since is held in the dispatcher's pool.
    Progress.Loaded.clear();
    Graphs.clear();
}

void LogicGraphSystem::RegisterCVars(ConsoleRegistry& console)
{
    RegisterLiveLimit(console, "logic.graphs.step_budget", StepBudget, 1048576.0,
                      "How many logic graph steps run in one tick. A graph is never stopped half way: those whose turn "
                      "does not come run first in the next tick, with their events kept.",
                      1.0);
    RegisterLiveLimit(console, "logic.graphs.event_capacity", EventCapacity, 65536.0,
                      "How many events one logic graph keeps until it runs. One more is refused, and whoever announced "
                      "it is told.",
                      1.0);
    Refusals.RegisterSwitch(console, "logic.graphs.log_refusals",
                            "Log a logic graph's step or hold that failed, with its reason: once per entity, step and "
                            "answer, for the first 256, until a zone detaches. On in development builds.");
}

LogicGraphSystem& RegisterLogicGraphSystem(EngineSchedule& schedule, World& world,
                                           const LogicGraphSystem::Services& services, ConsoleRegistry& console,
                                           LoggingProvider& logging)
{
    (void)LogicGraphPlacementsOf(world);
    (void)LogicGraphProgressOf(world);
    (void)EntitySlotStoreOf(world);
    LogicGraphSystem& system =
        schedule.Register<LogicGraphSystem>(world, services, logging.GetLogger<LogicGraphSystem>());
    system.RegisterCVars(console);
    PlayRecordingSourcesOf(world).Set({ .Kind = std::string(kLogicGraphLane),
                                        .Write = [&system](World&, PlayRecordingWriter& out) {
                                            system.WriteHistory(out);
                                        } });
    return system;
}

std::vector<std::string> LogicGraphSystem::DescribeWaiting(EntityId entity)
{
    std::vector<std::string> lines;
    const LogicGraphHost host = HostAt(Host.Clock.GetTickIndex(), Host.Clock.GetFixedDt());
    for (const std::unique_ptr<Placed>& placed : Graphs)
    {
        if (entity.IsValid() && placed->Run.Self != entity)
            continue;
        lines.push_back(std::format("{} runs '{}'", EntityNameForLog(Entities, placed->Run.Self),
                                    placed->Stored != nullptr ? std::string_view(placed->Stored->Path) : "nothing"));
        if (placed->Run.Graph == nullptr)
            lines.emplace_back("  it does not compile");
        else if (Following && placed->ToldBy == 0)
            lines.emplace_back("  the authority has not told how far it has got");
        else
            DescribeWhatLogicGraphWaitsFor(placed->Run, host, Judging, lines);
    }
    return lines;
}

std::vector<LogicGraphListening> LogicGraphSystem::EventsListenedForBy(EntityId entity)
{
    const auto found = ByEntity.find(entity);
    if (found == ByEntity.end() || found->second->Run.Graph == nullptr)
        return {};
    return EventsLogicGraphListensFor(found->second->Run, HostAt(Host.Clock.GetTickIndex(), Host.Clock.GetFixedDt()),
                                      Judging);
}
