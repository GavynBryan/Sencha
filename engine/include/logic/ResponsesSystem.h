#pragma once

#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredValue.h>
#include <authored/VerbDispatcher.h>
#include <ecs/ComponentId.h>
#include <ecs/EntityId.h>
#include <ecs/StoragePartitionId.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <logic/ResponseSet.h>
#include <logic/VerbSequenceRunner.h>
#include <time/SimClock.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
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

enum class ResponseReadiness : std::uint8_t
{
    Unanswered,
    Blocked,
    Available,
};

struct ResponseAvailability
{
    ResponseReadiness Readiness = ResponseReadiness::Unanswered;
    bool RuntimeStateKnown = false;
};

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

    // Docs: gameplay/responses.md, "Availability".
    template<HasAuthoredEvent E>
    [[nodiscard]] ResponseAvailability Availability(EntityId subject, const E& occurrence)
    {
        AuthoredAnnouncement announcement = Host.Events.Compose(subject, occurrence);
        return Judge(announcement);
    }

    // Ahead of every system that applies what a command asks for.
    static void Order(SystemOrder& order);

    void FixedLogic(FixedLogicContext& ctx);
    void ZoneResidency(ZoneResidencyContext& ctx);
    void Shutdown();

    void SetCapacity(std::size_t activations);
    void SetCommandBudget(std::size_t commands);
    // Whether a failed command is logged, once per entity, binding, command and answer.
    void SetLogRefusals(bool log) { LogRefusals = log; }
    [[nodiscard]] bool LogsRefusals() const { return LogRefusals; }
    // How many distinct failures are logged before the rest are only counted.
    static constexpr std::size_t kLoggedRefusals = 256;
    [[nodiscard]] std::size_t Capacity() const { return QueueCapacity; }
    [[nodiscard]] std::size_t CommandBudget() const { return Budget; }
    [[nodiscard]] std::size_t Pending() const { return Queue.size(); }
    [[nodiscard]] std::size_t TrackedCooldowns() const { return Cooldowns.size(); }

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
        // recipient's zone went dormant or unloaded.
        std::uint64_t Abandoned = 0;
    };
    [[nodiscard]] const Counters& Stats() const { return Counts; }

private:
    // An admitted response, with everything it needs captured: a recipient that
    // ends before the pass still runs it, and nothing here points into ECS storage.
    // One that was answered holds no occurrence.
    struct Activation
    {
        EntityId Recipient;
        EntityId Instigator;
        StoragePartitionId Partition;
        ResponseSetKey Set{};
        VerbSequenceKey Sequence{};
        std::uint64_t KeyHash = 0;
        std::uint64_t Tick = 0;
        HeldOccurrence Occurrence;
        std::uint8_t Binding = 0;
        bool Once = false;
        ResponseCooldownScope Scope = ResponseCooldownScope::Binding;
        float CooldownSeconds = 0.0f;
    };

    struct CooldownKey
    {
        EntityId Recipient;
        std::uint64_t KeyHash = 0;
        EntityId Instigator;
        friend bool operator==(const CooldownKey&, const CooldownKey&) = default;
    };

    struct CooldownHash
    {
        std::size_t operator()(const CooldownKey& key) const
        {
            const EntityIdHash hash;
            return (hash(key.Recipient) * 31u ^ static_cast<std::size_t>(key.KeyHash)) * 31u ^ hash(key.Instigator);
        }
    };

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
    [[nodiscard]] static bool ListensAt(const ResponseBindingDesc& binding, EntityId recipient, const Place& place);
    [[nodiscard]] const Responses* ResponsesOf(EntityId entity) const;
    // Null too while its zone runs no logic.
    [[nodiscard]] const Responses* AwakeResponsesOf(EntityId entity) const;

    ResponseAvailability Judge(AuthoredAnnouncement& announcement);
    void JudgeBindings(ResponseDefinitions& definitions, EntityId recipient, const Place& place,
                       AuthoredAnnouncement& announcement, ResponseAvailability& answer);

    const CompiledVerbSequence* ResolveSequence(ResponseDefinitions& definitions, VerbSequenceKey sequence);
    [[nodiscard]] bool Cooling(EntityId recipient, std::uint64_t keyHash, ResponseCooldownScope scope,
                               EntityId instigator, std::uint64_t tick) const;
    void RunQueue(FixedLogicContext& ctx);
    [[nodiscard]] Standing StandingOf(const FixedLogicContext& ctx, const Activation& activation) const;
    // The commands it was asked to run, at least one.
    std::size_t Run(FixedLogicContext& ctx, ResponseDefinitions& definitions, const Activation& activation);
    void RecordRun(FixedLogicContext& ctx, const Activation& activation);
    [[nodiscard]] bool SpentThisPass(const Activation& activation) const;
    void DropAnswered();
    void ReportRefusal(World& world, ResponseDefinitions& definitions, const Activation& activation,
                       const CompiledVerbSequence& sequence, const LogicFlowOutcome& outcome);

    World& Entities;
    Services Host;
    Logger& Log;
    VerbSequenceRunner Runner;
    ComponentId ResponsesComponent = InvalidComponentId;
    AuthoredEventReceiverToken Receiving;

    std::vector<Activation> Queue;
    std::vector<std::pair<EntityId, std::uint64_t>> ConsumedThisPass;
    std::vector<AuthoredValue> RunPorts;
    std::vector<EntityId> Listening;
    // Zones that run no logic; nothing in them listens.
    StoragePartitionSet Dormant;
    std::unordered_map<CooldownKey, std::uint64_t, CooldownHash> Cooldowns;
    std::size_t QueueCapacity = 256;
    std::size_t Budget = 1024;
    std::uint64_t ReportedCompiles = 0;
    bool QueueFullReported = false;
    bool LogRefusals = false;
    std::array<std::uint64_t, kLoggedRefusals> LoggedRefusals{};
    std::size_t LoggedRefusalCount = 0;
    bool RefusalLogStopped = false;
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
