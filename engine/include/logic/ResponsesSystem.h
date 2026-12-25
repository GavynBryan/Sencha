#pragma once

#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredValue.h>
#include <authored/RefusalLog.h>
#include <authored/VerbDispatcher.h>
#include <ecs/ComponentId.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <ecs/World.h>
#include <logic/DormantZones.h>
#include <logic/ResponseMemory.h>
#include <logic/ResponseSet.h>
#include <logic/VerbSequenceRunner.h>
#include <time/SimClock.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

class AssetRegistry;
class AuthoredQueryDispatcher;
class ConsoleRegistry;
class DataAssetCache;
class EngineSchedule;
class Logger;
class LoggingProvider;
class SystemOrder;
struct FixedLogicContext;
struct Responses;
struct ZoneResidencyContext;

// Runs entities' authored responses: an announcement is captured by the bindings
// that answer it and run at the first pass of a later tick, on the authority only.
// docs/gameplay/responses.md, "Runtime semantics".
class ResponsesSystem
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

    ResponsesSystem(World& world, const Services& services, Logger& log);
    ~ResponsesSystem() { Shutdown(); }
    ResponsesSystem(const ResponsesSystem&) = delete;
    ResponsesSystem& operator=(const ResponsesSystem&) = delete;

    static void Order(SystemOrder& order);

    void FixedLogic(FixedLogicContext& ctx);
    void ZoneResidency(ZoneResidencyContext& ctx);
    void Shutdown();

    void SetCapacity(std::size_t activations);
    void SetCommandBudget(std::size_t commands);
    // Whether a failed command is logged, once per entity, binding, command and answer.
    void SetLogRefusals(bool log) { Refusals.SetOn(log); }
    void RegisterCVars(ConsoleRegistry& console);
    [[nodiscard]] std::size_t Capacity() const { return QueueCapacity; }
    [[nodiscard]] std::size_t CommandBudget() const { return Budget; }
    [[nodiscard]] std::size_t Pending() const { return Memory->Waiting.size(); }

    struct Counters
    {
        // Entities whose bindings an announcement was matched against.
        std::uint64_t Offered = 0;
        // Bindings that admitted an occurrence into the queue.
        std::uint64_t Admitted = 0;
        // Held back by a disabled or consumed binding, a cooldown, or a condition.
        std::uint64_t Gated = 0;
        // Conditions held and the commands ran.
        std::uint64_t Activations = 0;
        std::uint64_t Invoked = 0;
        std::uint64_t Failed = 0;
        // Refused admission because the queue was full.
        std::uint64_t Refused = 0;
        // Dropped before running: the binding or its schema changed, or the
        // recipient went with its zone.
        std::uint64_t Abandoned = 0;
    };
    [[nodiscard]] const Counters& Stats() const { return Counts; }

private:
    enum class Standing : std::uint8_t
    {
        Answers,
        Gated,
        Abandoned,
    };

    // Where an event is announced, as the bindings that listen elsewhere name it.
    struct Place
    {
        AuthoredEventAddress At;
        PersistentEntityId Identity;
    };

    void Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt);
    void Admit(EntityId recipient, const Place& place, AuthoredAnnouncement& announcement,
               AuthoredEventReceipt& receipt);
    [[nodiscard]] Place PlaceOf(const AuthoredEventAddress& at, const ResponseListeners& listeners) const;
    void CollectListeners(ResponseDefinitions& definitions, const Place& place, std::vector<EntityId>& out);
    [[nodiscard]] bool ListensAt(const ResponseBindingDesc& binding, EntityId recipient, const Place& place) const;
    [[nodiscard]] const Responses* ResponsesOf(EntityId entity) const;
    [[nodiscard]] HeldList<EntitySlotLists> SlotsHeldFor(EntityId recipient) const;
    // Null too while its zone runs no logic.
    [[nodiscard]] const Responses* AwakeResponsesOf(EntityId entity) const;

    void Judge(AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer);
    void JudgeBindings(ResponseDefinitions& definitions, EntityId recipient, const Place& place,
                       AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer);

    const CompiledVerbSequence* ResolveSequence(ResponseDefinitions& definitions, VerbSequenceKey sequence);
    // Whom a cooldown of `scope` holds back.
    [[nodiscard]] PersistableRef HeldBack(ResponseCooldownScope scope, EntityId instigator) const;
    [[nodiscard]] bool Cooling(EntityId recipient, std::uint64_t keyHash, ResponseCooldownScope scope,
                               EntityId instigator, std::uint64_t tick) const;
    // Of binding `index` of `responses`, whichever tick it happened in.
    [[nodiscard]] WaitingResponse Capture(EntityId recipient, const Responses& responses, const ResponseSetView& set,
                                          std::size_t index, HeldOccurrence occurrence, PersistentEntityId source,
                                          std::int64_t tick) const;
    void Remember(EntityId entity);
    // Answers whether it was otherwise.
    bool SetRemembers(EntityId entity, bool remembers);
    void ForgetWhatIsOver(std::uint64_t tick);
    // Puts what waited for a zone that now runs, or was loaded with it, ahead of the rest.
    void WakeWaiting(const FixedLogicContext& ctx);
    void TakeLoaded(const FixedLogicContext& ctx, std::vector<WaitingResponse>& out);
    // The recipient's, or the one it was in when it ended.
    [[nodiscard]] StoragePartitionId PartitionOf(const WaitingResponse& waiting) const;
    [[nodiscard]] bool WentWithItsZone(const WaitingResponse& waiting) const;
    void RunQueue(FixedLogicContext& ctx);
    [[nodiscard]] Standing StandingOf(const FixedLogicContext& ctx, const WaitingResponse& activation) const;
    // The commands it was asked to run, at least one.
    std::size_t Run(FixedLogicContext& ctx, ResponseDefinitions& definitions, const WaitingResponse& activation);
    void RecordRun(FixedLogicContext& ctx, const WaitingResponse& activation);
    // Of those that have not waited for their zone.
    [[nodiscard]] bool IsQueueFull() const;
    [[nodiscard]] bool SpentThisPass(const WaitingResponse& activation) const;
    void DropAnswered();
    void ReportRefusal(World& world, ResponseDefinitions& definitions, const WaitingResponse& activation,
                       const CompiledVerbSequence& sequence, const LogicFlowOutcome& outcome);

    World& Entities;
    Services Host;
    Logger& Log;
    VerbSequenceRunner Runner;
    ComponentId ResponsesComponent = InvalidComponentId;
    AuthoredEventReceiverToken Receiving;

    // The World's. None once this has shut down.
    ResponseMemory* Memory = nullptr;
    std::vector<EntityId> StillWaiting;
    std::vector<std::pair<EntityId, std::uint64_t>> ConsumedThisPass;
    std::vector<AuthoredValue> RunPorts;
    std::vector<EntityId> Listening;
    DormantZones Dormant;
    std::uint32_t QueueCapacity = 256;
    std::uint32_t Budget = 1024;
    std::uint64_t ReportedCompiles = 0;
    bool QueueFullReported = false;
    RefusalLog Refusals;
    Counters Counts;
    VerbSequenceRunner JudgeRunner;
    std::vector<AuthoredValue> JudgePorts;
    std::vector<EntityId> JudgeListening;
};

// The system and the cvars that bound it. Called by
// the host that owns the dispatcher, before content that places responses loads.
ResponsesSystem& RegisterResponsesSystem(EngineSchedule& schedule, World& world,
                                         const ResponsesSystem::Services& services, ConsoleRegistry& console,
                                         LoggingProvider& logging);
