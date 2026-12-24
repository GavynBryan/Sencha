#include <logic/ResponsesSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/EntityText.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/Responses.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistentIdComponent.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace
{
bool SwitchedOff(const Responses& responses, std::uint32_t bit)
{
    return ((responses.Disabled | responses.Consumed) & bit) != 0;
}

// Whoever the event's declaration says is responsible, or no one.
EntityId InstigatorOf(const CompiledResponseBinding& binding, const AuthoredOccurrence& occurrence)
{
    EntityId instigator;
    if (binding.InstigatorMember < occurrence.Payload.Size())
        (void)occurrence.Payload.TryGetEntity(binding.InstigatorMember, instigator);
    return instigator;
}

// In the order of kResponsePorts, then the payload.
void FillPorts(EntityId self, const AuthoredOccurrence& occurrence, std::vector<AuthoredValue>& ports)
{
    const std::span<const AuthoredValue> payload = occurrence.Payload.Values();
    ports.resize(kResponsePorts.size() + payload.size());
    ports[0] = AuthoredValue::Entity(self);
    ports[1] = AuthoredValue::Entity(occurrence.At.Source);
    std::ranges::copy(payload, ports.begin() + kResponsePorts.size());
}

const CompiledVerbSequence kEmptySequence{};

#ifdef NDEBUG
constexpr bool kLogRefusalsByDefault = false;
#else
constexpr bool kLogRefusalsByDefault = true;
#endif

std::uint64_t Mix(std::uint64_t hash, std::uint64_t value)
{
    return (hash ^ value) * 0x100000001b3ull;
}
} // namespace

ResponsesSystem::ResponsesSystem(World& world, const Services& services, Logger& log)
    : Entities(world)
    , Host(services)
    , Log(log)
    , LogRefusals(kLogRefusalsByDefault)
{
    if (world.IsRegistered<Responses>())
        ResponsesComponent = world.GetComponentId<Responses>();
    Receiving = Host.Events.Receive<&ResponsesSystem::Take>(*this);
}

void ResponsesSystem::SetCapacity(std::size_t activations)
{
    QueueCapacity = std::max<std::size_t>(activations, 1);
}

void ResponsesSystem::SetCommandBudget(std::size_t commands)
{
    Budget = std::max<std::size_t>(commands, 1);
}

bool ResponsesSystem::Cooling(EntityId recipient, std::uint64_t keyHash, ResponseCooldownScope scope,
                              EntityId instigator, std::uint64_t tick) const
{
    if (Cooldowns.empty())
        return false;
    const CooldownKey key{ recipient, keyHash,
                           scope == ResponseCooldownScope::Instigator ? instigator : EntityId{} };
    const auto found = Cooldowns.find(key);
    return found != Cooldowns.end() && found->second > tick;
}

const CompiledVerbSequence* ResponsesSystem::ResolveSequence(ResponseDefinitions& definitions, VerbSequenceKey sequence)
{
    const CompiledVerbSequence* compiled = definitions.Sequences.Resolve(sequence, Entities, Host.Assets, Host.DataAssets);
    if (definitions.Sequences.CompileCount() != ReportedCompiles)
    {
        ReportedCompiles = definitions.Sequences.CompileCount();
        for (const std::string& diagnostic : definitions.Sequences.Diagnostics(sequence))
            Log.Error("response sequence: {}", diagnostic);
    }
    return compiled;
}

const Responses* ResponsesSystem::ResponsesOf(EntityId entity) const
{
    if (!entity.IsValid() || ResponsesComponent == InvalidComponentId)
        return nullptr;
    return static_cast<const Responses*>(std::as_const(Entities).GetComponentRaw(entity, ResponsesComponent));
}

HeldList<EntitySlotLists> ResponsesSystem::SlotsHeldFor(EntityId recipient) const
{
    const EntitySlots* slots = std::as_const(Entities).TryGetIfRegistered<EntitySlots>(recipient);
    return slots != nullptr ? HeldList<EntitySlotLists>(EntitySlotStoreOf(Entities).Lists(), slots->List)
                            : HeldList<EntitySlotLists>();
}

ResponsesSystem::Place ResponsesSystem::PlaceOf(const AuthoredEventAddress& at,
                                                const ResponseListeners& listeners) const
{
    Place place{ .At = at, .Identity = {} };
    if (!listeners.NamesPlaces())
        return place;
    if (const PersistentIdComponent* named = std::as_const(Entities).TryGetIfRegistered<PersistentIdComponent>(at.Source))
        place.Identity = named->Id;
    return place;
}

// The entity it happened at, and those listening for it there or anywhere, in entity order.
void ResponsesSystem::CollectListeners(ResponseDefinitions& definitions, const Place& place,
                                       std::vector<EntityId>& out)
{
    out.clear();
    if (ResponsesOf(place.At.Source) != nullptr)
        out.push_back(place.At.Source);
    if (place.Identity.IsValid())
        definitions.Listeners.CollectAt(place.At.Event, place.Identity, out);
    if (definitions.Listeners.HearsInSlots(place.At.Event))
        EntitySlotStoreOf(Entities).CollectHolders(place.At.Source, place.Identity, out);
    if (place.At.HeardAnywhere)
        definitions.Listeners.CollectAnywhere(place.At.Event, out);
    if (out.size() < 2)
        return;
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
}

bool ResponsesSystem::ListensAt(const ResponseBindingDesc& binding, EntityId recipient, const Place& place) const
{
    switch (binding.From)
    {
    case ResponseHearing::Self:
        return recipient == place.At.Source;
    case ResponseHearing::Entity:
        return place.Identity.IsValid() && binding.FromEntity == place.Identity;
    case ResponseHearing::Slot:
    {
        const EntitySlot* slot = FindEntitySlot(EntitySlotsOf(Entities, recipient), binding.FromSlot);
        return slot != nullptr && SlotHolds(*slot, place.At.Source, place.Identity);
    }
    case ResponseHearing::Anywhere:
        return place.At.HeardAnywhere;
    }
    return false;
}

ResponseAvailability ResponsesSystem::Judge(AuthoredAnnouncement& announcement)
{
    ResponseAvailability answer{ .RuntimeStateKnown = IsSimulationAuthority(Entities) };
    ResponseDefinitions* definitions = Entities.TryGetResource<ResponseDefinitions>();
    if (!announcement.At().Event.IsValid() || definitions == nullptr)
        return answer;
    definitions->Listeners.Refresh(definitions->Sets, Entities);
    // Who listens anywhere hears of every entity, which says nothing about this one.
    Place place = PlaceOf(announcement.At(), definitions->Listeners);
    place.At.HeardAnywhere = false;
    CollectListeners(*definitions, place, JudgeListening);
    for (const EntityId recipient : JudgeListening)
    {
        JudgeBindings(*definitions, recipient, place, announcement, answer);
        if (answer.Readiness == ResponseReadiness::Available)
            break;
    }
    return answer;
}

void ResponsesSystem::JudgeBindings(ResponseDefinitions& definitions, EntityId recipient, const Place& place,
                                    AuthoredAnnouncement& announcement, ResponseAvailability& answer)
{
    const Responses* responses = ResponsesOf(recipient);
    if (responses == nullptr)
        return;
    const std::uint64_t now = Host.Clock.GetTickIndex();
    const ResponseSetView set = definitions.Sets.Resolve(responses->Set, Entities);
    for (std::size_t i = 0; i < set.Bindings.size(); ++i)
    {
        const ResponseBindingDesc& binding = set.Bindings[i];
        if (set.Compiled[i].Event != place.At.Event || !ListensAt(binding, recipient, place))
            continue;
        answer.Readiness = ResponseReadiness::Blocked;
        if (answer.RuntimeStateKnown && SwitchedOff(*responses, 1u << i))
            continue;
        const HeldOccurrence occurrence = announcement.Hold();
        if (!occurrence)
            return;
        const EntityId instigator = InstigatorOf(set.Compiled[i], *occurrence);
        if (answer.RuntimeStateKnown && Cooling(recipient, binding.KeyHash, binding.CooldownScope, instigator, now))
            continue;
        const CompiledVerbSequence* sequence = ResolveSequence(definitions, binding.Sequence);
        FillPorts(recipient, *occurrence, JudgePorts);
        const SequenceRun run{
            .Entities = Entities,
            .Verbs = Host.Verbs,
            .Events = &Host.Events,
            .Queries = Host.Queries,
            .Tags = Entities.TryGetResource<GameplayTagRegistry>(),
            .Ports = JudgePorts,
            .Slots = EntitySlotsOf(Entities, recipient),
            .Source = VerbInvocationSource{ .Producer = recipient, .Instigator = instigator, .Tick = now },
        };
        if (JudgeRunner.Holds(sequence != nullptr ? *sequence : kEmptySequence, run))
        {
            answer.Readiness = ResponseReadiness::Available;
            return;
        }
    }
}

void ResponsesSystem::Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt& receipt)
{
    ResponseDefinitions* definitions = Entities.TryGetResource<ResponseDefinitions>();
    if (definitions == nullptr || !IsSimulationAuthority(Entities))
        return;
    definitions->Listeners.Refresh(definitions->Sets, Entities);
    const Place place = PlaceOf(announcement.At(), definitions->Listeners);
    CollectListeners(*definitions, place, Listening);
    for (const EntityId recipient : Listening)
        Admit(recipient, place, announcement, receipt);
}

void ResponsesSystem::Admit(EntityId recipient, const Place& place, AuthoredAnnouncement& announcement,
                            AuthoredEventReceipt& receipt)
{
    const Responses* responses = ResponsesOf(recipient);
    const StoragePartitionId partition = Entities.GetEntityPartition(recipient);
    if (responses == nullptr || Dormant.Contains(partition))
        return;
    ++Counts.Offered;
    ResponseDefinitions& definitions = Entities.GetResource<ResponseDefinitions>();
    const std::uint64_t now = Host.Clock.GetTickIndex();
    const ResponseSetView set = definitions.Sets.Resolve(responses->Set, Entities);
    for (std::size_t i = 0; i < set.Bindings.size(); ++i)
    {
        const ResponseBindingDesc& binding = set.Bindings[i];
        if (set.Compiled[i].Event != place.At.Event || !ListensAt(binding, recipient, place))
            continue;
        if (SwitchedOff(*responses, 1u << i))
        {
            ++Counts.Gated;
            continue;
        }
        HeldOccurrence occurrence = announcement.Hold();
        if (!occurrence)
            return;
        const EntityId instigator = InstigatorOf(set.Compiled[i], *occurrence);
        // Cooling is judged now, whenever the event happened.
        if (Cooling(recipient, binding.KeyHash, binding.CooldownScope, instigator, now))
        {
            ++Counts.Gated;
            continue;
        }
        if (Queue.size() >= QueueCapacity)
        {
            ++Counts.Refused;
            ++receipt.NoRoom;
            if (!QueueFullReported)
            {
                QueueFullReported = true;
                Log.Warn("responses: activation queue full ({}); raise logic.responses.queue_capacity",
                         QueueCapacity);
            }
            continue;
        }
        Queue.push_back(Activation{
            .Recipient = recipient,
            .Instigator = instigator,
            .Partition = partition,
            .Set = responses->Set,
            .Sequence = binding.Sequence,
            .KeyHash = binding.KeyHash,
            .Tick = announcement.HappenedAt().value_or(now),
            .Occurrence = std::move(occurrence),
            .Slots = SlotsHeldFor(recipient),
            .Binding = static_cast<std::uint8_t>(i),
            .Once = binding.Once,
            .Scope = binding.CooldownScope,
            .CooldownSeconds = binding.CooldownSeconds,
        });
        ++receipt.Admitted;
        ++Counts.Admitted;
    }
}

bool ResponsesSystem::SpentThisPass(const Activation& activation) const
{
    return std::ranges::find(ConsumedThisPass, std::pair{ activation.Recipient, activation.KeyHash })
        != ConsumedThisPass.end();
}

// A recipient that still exists answers from its live state; one that ended
// runs what it captured, unless its zone is gone.
ResponsesSystem::Standing ResponsesSystem::StandingOf(const FixedLogicContext& ctx, const Activation& activation) const
{
    const AuthoredEventAddress& at = activation.Occurrence->At;
    if (SpentThisPass(activation))
        return Standing::Gated;
    if (Host.Events.Registry().Revision(at.Event) != at.Contract)
        return Standing::Abandoned;
    if (Entities.IsAlive(activation.Recipient))
    {
        const Responses* responses = ResponsesOf(activation.Recipient);
        if (!ctx.Partitions.Contains(Entities.GetEntityPartition(activation.Recipient)) || responses == nullptr
            || responses->Set != activation.Set)
            return Standing::Abandoned;
        if (SwitchedOff(*responses, 1u << activation.Binding))
            return Standing::Gated;
    }
    else if (!ctx.Partitions.Contains(activation.Partition))
    {
        return Standing::Abandoned;
    }
    return Cooling(activation.Recipient, activation.KeyHash, activation.Scope, activation.Instigator,
                   ctx.Time.TickIndex)
        ? Standing::Gated
        : Standing::Answers;
}

void ResponsesSystem::RunQueue(FixedLogicContext& ctx)
{
    ResponseDefinitions* definitions = ctx.Entities.TryGetResource<ResponseDefinitions>();
    if (definitions == nullptr)
        return;
    ConsumedThisPass.clear();
    std::size_t spent = 0;
    const std::size_t waiting = Queue.size();
    for (std::size_t index = 0; index < waiting && spent < Budget; ++index)
    {
        if (Queue[index].Tick >= ctx.Time.TickIndex)
            continue;
        // Taken out: a command may announce, which grows the queue it lives in.
        const Activation activation = std::move(Queue[index]);
        switch (StandingOf(ctx, activation))
        {
        case Standing::Answers: spent += Run(ctx, *definitions, activation); break;
        case Standing::Gated: ++Counts.Gated; break;
        case Standing::Abandoned: ++Counts.Abandoned; break;
        }
    }
    DropAnswered();
}

std::size_t ResponsesSystem::Run(FixedLogicContext& ctx, ResponseDefinitions& definitions,
                                 const Activation& activation)
{
    World& world = ctx.Entities;
    const CompiledVerbSequence* resolved = ResolveSequence(definitions, activation.Sequence);
    const CompiledVerbSequence& sequence = resolved != nullptr ? *resolved : kEmptySequence;
    FillPorts(activation.Recipient, *activation.Occurrence, RunPorts);
    const SequenceRun run{
        .Entities = world,
        .Verbs = Host.Verbs,
        .Events = &Host.Events,
        .Queries = Host.Queries,
        .Tags = world.TryGetResource<GameplayTagRegistry>(),
        .Ports = RunPorts,
        .Slots = activation.Slots.Read(),
        .Source = VerbInvocationSource{ .Producer = activation.Recipient,
                                        .Instigator = activation.Instigator,
                                        .Tick = ctx.Time.TickIndex,
                                        .RelayToPeers = true },
    };
    const SequenceOutcome outcome = Runner.Run(sequence, run);
    if (outcome.Held)
    {
        ++Counts.Activations;
        Counts.Invoked += outcome.Commands.Done;
        Counts.Failed += outcome.Commands.Failed;
        if (outcome.Commands.Failed > 0 && LogRefusals)
            ReportRefusal(world, definitions, activation, sequence, outcome.Commands);
        RecordRun(ctx, activation);
    }
    else
    {
        ++Counts.Gated;
    }
    return std::max<std::size_t>(1, sequence.Table.Steps.size());
}

void ResponsesSystem::RecordRun(FixedLogicContext& ctx, const Activation& activation)
{
    if (const std::uint64_t cooldown = TicksToCover(activation.CooldownSeconds, ctx.Time.DeltaSeconds); cooldown > 0)
    {
        const CooldownKey key{ activation.Recipient, activation.KeyHash,
                               activation.Scope == ResponseCooldownScope::Instigator ? activation.Instigator
                                                                                     : EntityId{} };
        Cooldowns[key] = ctx.Time.TickIndex + cooldown;
    }
    if (!activation.Once)
        return;
    // Looked up again: a command may have moved the row or ended it.
    if (auto* responses =
            static_cast<Responses*>(ctx.Entities.GetComponentRaw(activation.Recipient, ResponsesComponent));
        responses != nullptr && responses->Set == activation.Set)
        responses->Consumed |= 1u << activation.Binding;
    ConsumedThisPass.emplace_back(activation.Recipient, activation.KeyHash);
}

// What waits keeps its order, ahead of what this pass admitted. A once-binding
// that ran takes the rest of its waiting occurrences with it.
void ResponsesSystem::DropAnswered()
{
    std::erase_if(Queue, [&](const Activation& activation) {
        if (!activation.Occurrence)
            return true;
        const bool spent = SpentThisPass(activation);
        Counts.Gated += spent ? 1 : 0;
        return spent;
    });
}

void ResponsesSystem::ReportRefusal(World& world, ResponseDefinitions& definitions, const Activation& activation,
                                    const CompiledVerbSequence& sequence, const LogicFlowOutcome& outcome)
{
    if (RefusalLogStopped)
        return;
    std::uint64_t hash = 0xcbf29ce484222325ull;
    hash = Mix(hash, (static_cast<std::uint64_t>(activation.Recipient.Index) << 32) | activation.Recipient.Generation);
    hash = Mix(hash, activation.KeyHash);
    hash = Mix(hash, outcome.FirstFailedStep);
    hash = Mix(hash, (static_cast<std::uint64_t>(outcome.FirstFailure.Status) << 16) | outcome.FirstFailure.Detail);
    const auto logged = LoggedRefusals.begin() + static_cast<std::ptrdiff_t>(LoggedRefusalCount);
    if (std::find(LoggedRefusals.begin(), logged, hash) != logged)
        return;
    if (LoggedRefusalCount == LoggedRefusals.size())
    {
        RefusalLogStopped = true;
        Log.Warn("responses: {} distinct failed commands were logged; further ones are counted, not logged, until "
                 "a zone detaches",
                 LoggedRefusals.size());
        return;
    }
    LoggedRefusals[LoggedRefusalCount++] = hash;

    const ResponseSetView set = definitions.Sets.Resolve(activation.Set, world);
    const std::string_view key =
        activation.Binding < set.Bindings.size() ? std::string_view(set.Bindings[activation.Binding].Key) : "?";
    const CompiledLogicStep& command = sequence.Table.Steps[outcome.FirstFailedStep];
    std::string entity;
    AppendEntityText(entity, activation.Recipient);
    Log.Warn("responses: '{}'.{} {} ({}) {}", entity, key, command.Key, command.About,
             DescribeVerbAnswer(Host.Verbs.Registry(), outcome.FirstFailedVerb, outcome.FirstFailure));
}

void ResponsesSystem::FixedLogic(FixedLogicContext& ctx)
{
    World& world = ctx.Entities;
    if (ResponsesComponent == InvalidComponentId && world.IsRegistered<Responses>())
        ResponsesComponent = world.GetComponentId<Responses>();
    if (!IsSimulationAuthority(world))
    {
        // A client runs nothing and remembers nothing it would have to unlearn.
        Queue.clear();
        Cooldowns.clear();
        return;
    }
    if (ResponsesComponent == InvalidComponentId)
        return;

    EntitySlotStoreOf(world).Lists().DropUnreferenced();
    // Compile stamps are read once here; every resolve this pass compares against them.
    if (ResponseDefinitions* definitions = world.TryGetResource<ResponseDefinitions>())
    {
        definitions->Sequences.Revalidate(world);
        definitions->Sets.Revalidate(world);
    }
    if (!Queue.empty())
        RunQueue(ctx);
    if (!Cooldowns.empty())
        std::erase_if(Cooldowns, [&](const auto& entry) { return entry.second <= ctx.Time.TickIndex; });
}

void ResponsesSystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    World& world = ctx.Entities;
    if (std::ranges::any_of(ctx.Changes, [](const ZoneResidencyChange& change) {
            return change.Kind == ZoneResidencyChangeKind::Detaching;
        }))
    {
        LoggedRefusalCount = 0;
        RefusalLogStopped = false;
    }
    for (const ZoneResidencyChange& change : ctx.Changes)
    {
        const bool detaching = change.Kind == ZoneResidencyChangeKind::Detaching;
        if (detaching || change.Current.Logic)
            (void)Dormant.Remove(change.Partition);
        else
            (void)Dormant.Add(change.Partition);
        if (!detaching && !(change.Previous.Logic && !change.Current.Logic))
            continue;
        std::erase_if(Queue, [&](const Activation& activation) { return activation.Partition == change.Partition; });
        std::erase_if(Cooldowns, [&](const auto& entry) {
            const EntityId recipient = entry.first.Recipient;
            return world.IsAlive(recipient) && world.GetEntityPartition(recipient) == change.Partition;
        });
    }
}

void ResponsesSystem::Shutdown()
{
    Receiving.Reset();
    Queue.clear();
    Cooldowns.clear();
}

ResponsesSystem& RegisterResponsesSystem(EngineSchedule& schedule, World& world,
                                         const ResponsesSystem::Services& services, ConsoleRegistry& console,
                                         LoggingProvider& logging)
{
    (void)ResponseDefinitionsOf(world);
    ResponsesSystem& system =
        schedule.Register<ResponsesSystem>(world, services, logging.GetLogger<ResponsesSystem>());

    (void)console.RegisterCVar({
        .Name = "logic.responses.queue_capacity",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(system.Capacity()),
        .CurrentValue = static_cast<std::int64_t>(system.Capacity()),
        .Flags = CVarFlags::None,
        .Help = "How many admitted responses may wait to run. Overflow refuses the occurrence "
                "rather than dropping one already admitted.",
        .Source = { "engine" },
        .Min = 1.0,
        .Max = 65536.0,
        .OnChange = [&system](const CVarChangeContext& ctx) {
            system.SetCapacity(static_cast<std::size_t>(std::get<std::int64_t>(ctx.NewValue)));
        },
    });
    (void)console.RegisterCVar({
        .Name = "logic.responses.command_budget",
        .Owner = "engine",
        .Type = CVarType::Int,
        .DefaultValue = static_cast<std::int64_t>(system.CommandBudget()),
        .CurrentValue = static_cast<std::int64_t>(system.CommandBudget()),
        .Flags = CVarFlags::None,
        .Help = "How many response commands run in one tick. Responses past it wait for the next tick, in order.",
        .Source = { "engine" },
        .Min = 1.0,
        .Max = 65536.0,
        .OnChange = [&system](const CVarChangeContext& ctx) {
            system.SetCommandBudget(static_cast<std::size_t>(std::get<std::int64_t>(ctx.NewValue)));
        },
    });
    (void)console.RegisterCVar({
        .Name = "logic.responses.log_refusals",
        .Owner = "engine",
        .Type = CVarType::Bool,
        .DefaultValue = kLogRefusalsByDefault,
        .CurrentValue = kLogRefusalsByDefault,
        .Flags = CVarFlags::None,
        .Help = "Log a response command the verb did not accept, with its reason: once per entity, binding, command "
                "and answer, for the first 256, until a zone detaches. On in development builds.",
        .Source = { "engine" },
        .OnChange = [&system](const CVarChangeContext& ctx) { system.SetLogRefusals(std::get<bool>(ctx.NewValue)); },
    });
    return system;
}
