#pragma once

#include <assets/data/DataAssetHandle.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/RefusalLog.h>
#include <ecs/EntityId.h>
#include <ecs/World.h>
#include <logic/DormantZones.h>
#include <logic/graph/LogicGraph.h>
#include <logic/graph/LogicGraphHistory.h>
#include <logic/graph/LogicGraphProgress.h>
#include <logic/graph/LogicGraphRunner.h>
#include <logic/graph/LogicGraphStore.h>
#include <logic/graph/LogicGraphWaiting.h>
#include <net/NetLastingFacts.h>
#include <time/SimClock.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class ConsoleRegistry;
class EngineSchedule;
class Logger;
class LoggingProvider;
class PlayRecordingWriter;
class SystemOrder;
struct NetWireNames;
struct FixedLogicContext;
struct ZoneResidencyContext;

struct LogicGraphCounters
{
    std::uint64_t Steps = 0;
    // Graphs whose turn came after the tick's steps ran out, and events there was no room to keep.
    std::uint64_t PutOff = 0;
    std::uint64_t EventsRefused = 0;
};

// How far a logic graph has got.
inline constexpr NetFactKind kLogicGraphFact{ 2 };

// Runs every LogicGraph in the World on the authority, once each tick after the responses
// and before anything moves. Any other machine only follows how far each has got.
// docs/gameplay/logic-graphs.md, "Running" and "On other machines".
class LogicGraphSystem
{
public:
    struct Services
    {
        const FixedSimulationLoop& Clock;
        VerbDispatcher& Verbs;
        AuthoredEventDispatcher& Events;
        const AuthoredQueryDispatcher* Queries = nullptr;
        const AssetRegistry* Assets = nullptr;
        const DataAssetCache* DataAssets = nullptr;
    };

    static constexpr std::uint32_t kStepBudget = 4096;
    static constexpr std::uint32_t kEventCapacity = 256;

    LogicGraphSystem(World& world, const Services& services, Logger& log);

    static void Order(SystemOrder& order);
    void FixedLogic(FixedLogicContext& ctx);
    void ZoneResidency(ZoneResidencyContext& ctx);
    void Shutdown();

    // Steps that run in one tick, over every graph. A graph is never stopped half way: once they
    // have run, those whose turn has not come run first in the next tick, with their events kept.
    void SetStepBudget(std::uint32_t steps) { StepBudget = std::max(steps, 1u); }
    // Events one graph keeps until it runs. Past them a new one is refused, and its announcer told.
    void SetEventCapacity(std::uint32_t events) { EventCapacity = std::max(events, 1u); }
    void SetLogRefusals(bool on) { Refusals.SetOn(on); }
    void RegisterCVars(ConsoleRegistry& console);

    // Authority: names, within a pass of `facts`, how far each graph has got. `tick` is the last that ran.
    void NameFacts(const NetWireNames& names, const NetZoneOfEntity& zoneOf, std::uint64_t tick, NetFactPublisher& facts);
    // Every other machine, once a frame: each graph here stands where the authority's did when it last told of it.
    // `tick` is the authority's.
    void Follow(const NetFactStore& facts, const NetWireNames& names, std::uint64_t tick);

    [[nodiscard]] const LogicGraphCounters& Counters() const { return Counts; }
    [[nodiscard]] const LogicGraphHistory& History() const { return Did; }
    // What its graphs did since `out` last had it. Where the history no longer has their beginning, a new recording
    // is told where each is.
    void WriteHistory(PlayRecordingWriter& out);
    // Null for an entity that runs none.
    [[nodiscard]] const LogicGraphRun* RunOf(EntityId entity) const;
    // What each graph is in the middle of and what it waits for, of `entity` or of all.
    [[nodiscard]] std::vector<std::string> DescribeWaiting(EntityId entity = {});
    // Nothing for an entity that runs none.
    [[nodiscard]] std::vector<LogicGraphListening> EventsListenedForBy(EntityId entity);

private:
    static constexpr std::uint64_t kNotPutOff = std::numeric_limits<std::uint64_t>::max();

    // One LogicGraph and what runs for it.
    struct Placed
    {
        Placed(EntityId entity, PersistentEntityId identity)
            : Run(entity, identity)
        {
        }

        DataAssetHandle Asset;
        LogicGraphSettingLists::HandleType Settings;
        std::shared_ptr<const StoredLogicGraph> Stored;
        // The compile it was last given.
        std::uint64_t Revision = 0;
        std::uint64_t Seed = 0;
        // Since which tick its turn has not come.
        std::uint64_t TurnDueSince = kNotPutOff;
        bool Still = false;
        // The fact that tells how far it has got, on a machine that follows; 0 while none does.
        std::uint64_t ToldBy = 0;
        // What it was told last could not be read, and was logged.
        bool Unreadable = false;
        LogicGraphRun Run;
    };

    void Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt);
    [[nodiscard]] bool CanHear(EntityId entity) const;
    // Its graph was looked at and does not compile.
    [[nodiscard]] bool HasNothingToRun(EntityId entity) const;
    // False, and the announcer told, when there is no room.
    bool Keep(std::vector<LogicHeardEvent>& events, AuthoredAnnouncement& announcement, PersistentEntityId source,
              AuthoredEventReceipt& receipt);
    void KeepForLoaded(AuthoredAnnouncement& announcement, PersistentEntityId source, AuthoredEventReceipt& receipt);
    // It is running, its zone runs logic and it has a step that hears the event.
    [[nodiscard]] bool HearsNow(const LogicGraphRun& run, AuthoredEventId event) const;
    void Offer(Placed& placed, AuthoredAnnouncement& announcement, PersistentEntityId source,
               AuthoredEventReceipt& receipt);
    void Judge(AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer);
    void JudgeRun(Placed& placed, const LogicHeardEvent& asked, AuthoredEventAvailability& answer);
    // Fills Asked.
    void CollectAsked(const AuthoredEventAddress& at, PersistentEntityId source);
    void CollectListeners(const AuthoredEventAddress& at, PersistentEntityId source, std::vector<Placed*>& out);

    [[nodiscard]] LogicGraphHost HostAt(std::uint64_t tick, double seconds);
    [[nodiscard]] LogicGraphStore::Host StoreHost() const;
    // Starts keeping graphs that were placed, and stops those whose component went.
    void MatchPlacements(const LogicGraphHost& host);
    void Place(EntityId entity, const LogicGraph& graph);
    void TakeCompiles(const LogicGraphHost& host, const StoragePartitionSet& awake);
    // Puts the graph it was last compiled to in its run, which goes on from where it was.
    void TakeCompile(Placed& placed, const LogicGraphHost& host);
    void IndexListeners();
    void CollectTurns(const StoragePartitionSet& awake);
    void RunAll(const FixedLogicContext& ctx, const LogicGraphHost& host);
    void PutOff(Placed& placed, std::uint64_t tick);
    void StopAll(const LogicGraphHost& host);
    // Whether this machine runs graphs or follows them. Changing over begins again.
    void SettleRole(const LogicGraphHost& host);
    void StopRun(Placed& placed, const LogicGraphHost& host);
    void ForgetTold(Placed& placed);
    void FollowFact(const NetFactStore::Fact& fact, const NetWireNames& names, std::uint64_t tick);
    void KeepRecords();
    void ReportFailure(const LogicGraphRecord& record);
    void ReportLosses(std::uint64_t putOffBefore, std::uint64_t refusedBefore);

    World& Entities;
    Services Host;
    Logger& Log;
    LogicGraphStore Store;
    // In the order they run: by identity, then those with none in entity order.
    std::vector<std::unique_ptr<Placed>> Graphs;
    std::unordered_map<EntityId, Placed*, EntityIdHash> ByEntity;
    // Those that listen for an event elsewhere than at their own entity or slots, by its id.
    std::unordered_map<AuthoredEventId, std::vector<Placed*>> Elsewhere;
    LogicGraphProgress& Progress;
    std::uint64_t PlacementsSeen = 0;
    // How many graphs were ever placed.
    std::uint64_t Placements = 0;
    bool Following = false;
    // The newest fact followed.
    std::uint64_t LastTold = 0;
    std::uint64_t Follows = 0;
    std::uint64_t Unnamed = 0;
    DormantZones Dormant;

    LogicGraphScratch Scratch;
    // Its own, since it is asked while a graph is running.
    LogicGraphScratch Judging;
    std::vector<EntityId> Holders;
    std::vector<Placed*> Listening;
    std::vector<Placed*> Asked;
    std::vector<Placed*> Turns;
    std::vector<std::string> Restarts;
    LogicGraphHistory Did{ kLogicGraphHistory };

    std::uint32_t StepBudget = kStepBudget;
    std::uint32_t EventCapacity = kEventCapacity;
    LogicGraphCounters Counts;
    // The counts when graphs began to be put off, or events refused; none while neither is.
    std::optional<std::uint64_t> PutOffSince;
    std::optional<std::uint64_t> RefusedSince;
    std::uint64_t RefusedAtLastTick = 0;
    RefusalLog Refusals;
    AuthoredEventReceiverToken Receiving;
};

LogicGraphSystem& RegisterLogicGraphSystem(EngineSchedule& schedule, World& world,
                                           const LogicGraphSystem::Services& services, ConsoleRegistry& console,
                                           LoggingProvider& logging);
