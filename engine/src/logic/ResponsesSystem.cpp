#include <logic/ResponsesSystem.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <authored/AuthoredEvaluator.h>
#include <core/console/LimitCVars.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/EntityText.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/CommandOrder.h>
#include <logic/Responses.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistentIdComponent.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

namespace
{
bool SwitchedOff(const Responses& responses, std::uint32_t bit)
{
    return ((responses.Disabled | responses.Consumed) & bit) != 0;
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
} // namespace

ResponsesSystem::ResponsesSystem(World& world, const Services& services, Logger& log)
    : Entities(world)
    , Host(services)
    , Log(log)
{
    if (world.IsRegistered<Responses>())
        ResponsesComponent = world.GetComponentId<Responses>();
    Memory = &ResponseMemoryOf(world);
    Memory->Tick = static_cast<std::int64_t>(Host.Clock.GetTickIndex()) - 1;
    Receiving = Host.Events.Receive<&ResponsesSystem::Take, &ResponsesSystem::Judge>(*this);
}

void ResponsesSystem::SetCapacity(std::size_t activations)
{
    QueueCapacity = static_cast<std::uint32_t>(std::max<std::size_t>(activations, 1));
}

void ResponsesSystem::SetCommandBudget(std::size_t commands)
{
    Budget = static_cast<std::uint32_t>(std::max<std::size_t>(commands, 1));
}

PersistableRef ResponsesSystem::HeldBack(ResponseCooldownScope scope, EntityId instigator) const
{
    return scope == ResponseCooldownScope::Instigator ? PersistableRefOf(Entities, instigator) : PersistableRef{};
}

bool ResponsesSystem::Cooling(EntityId recipient, std::uint64_t keyHash, ResponseCooldownScope scope,
                              EntityId instigator, std::uint64_t tick) const
{
    return !Memory->Cooling.empty() && Memory->IsCooling(recipient, keyHash, HeldBack(scope, instigator), tick);
}

void ResponsesSystem::Remember(EntityId entity)
{
    if (SetRemembers(entity, true))
        Memory->Remembering.push_back(entity);
}

// Read first: a write counts as a change of its chunk.
bool ResponsesSystem::SetRemembers(EntityId entity, bool remembers)
{
    const Responses* responses = ResponsesOf(entity);
    if (responses == nullptr || (responses->Remembers != 0) == remembers)
        return false;
    static_cast<Responses*>(Entities.GetComponentRaw(entity, ResponsesComponent))->Remembers = remembers ? 1u : 0u;
    return true;
}

void ResponsesSystem::ForgetWhatIsOver(std::uint64_t tick)
{
    std::erase_if(Memory->Cooling, [&](auto& entry) {
        std::erase_if(entry.second, [&](const ResponseCooldown& cooldown) { return cooldown.Until <= tick; });
        return entry.second.empty();
    });
    if (Memory->Remembering.empty())
        return;
    StillWaiting.clear();
    std::ranges::transform(Memory->Waiting, std::back_inserter(StillWaiting), &WaitingResponse::Recipient);
    std::ranges::transform(Memory->Asleep, std::back_inserter(StillWaiting), &WaitingResponse::Recipient);
    std::ranges::transform(Memory->Loaded, std::back_inserter(StillWaiting), &LoadedResponse::Recipient);
    std::ranges::sort(StillWaiting);
    std::erase_if(Memory->Remembering, [&](EntityId entity) {
        if (!Entities.IsAlive(entity))
            return true;
        const bool still = Memory->Cooling.contains(entity) || std::ranges::binary_search(StillWaiting, entity);
        SetRemembers(entity, still);
        return !still;
    });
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

const Responses* ResponsesSystem::AwakeResponsesOf(EntityId entity) const
{
    const Responses* responses = ResponsesOf(entity);
    return responses != nullptr && !Dormant.Contains(Entities.GetEntityPartition(entity)) ? responses : nullptr;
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

void ResponsesSystem::Judge(AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer)
{
    ResponseDefinitions* definitions = Entities.TryGetResource<ResponseDefinitions>();
    if (definitions == nullptr)
        return;
    definitions->Listeners.Refresh(definitions->Sets, Entities);
    const Place place = PlaceOf(announcement.At(), definitions->Listeners);
    CollectListeners(*definitions, place, JudgeListening);
    for (const EntityId recipient : JudgeListening)
    {
        JudgeBindings(*definitions, recipient, place, announcement, answer);
        if (answer.Readiness == AuthoredEventReadiness::Available)
            return;
    }
}

void ResponsesSystem::JudgeBindings(ResponseDefinitions& definitions, EntityId recipient, const Place& place,
                                    AuthoredAnnouncement& announcement, AuthoredEventAvailability& answer)
{
    const Responses* responses = AwakeResponsesOf(recipient);
    if (responses == nullptr)
        return;
    const std::uint64_t now = Host.Clock.GetTickIndex();
    // No other machine is told what is switched off or cooling down.
    const bool knowsState = IsSimulationAuthority(Entities);
    const ResponseSetView set = definitions.Sets.Resolve(responses->Set, Entities);
    for (std::size_t i = 0; i < set.Bindings.size(); ++i)
    {
        const ResponseBindingDesc& binding = set.Bindings[i];
        if (set.Compiled[i].Event != place.At.Event || !ListensAt(binding, recipient, place))
            continue;
        answer.Readiness = AuthoredEventReadiness::Blocked;
        answer.RuntimeStateKnown = answer.RuntimeStateKnown && knowsState;
        if (knowsState && SwitchedOff(*responses, 1u << i))
            continue;
        const HeldOccurrence occurrence = announcement.Hold();
        if (!occurrence)
            return;
        const EntityId instigator = occurrence->Instigator(set.Compiled[i].InstigatorMember);
        if (knowsState && Cooling(recipient, binding.KeyHash, binding.CooldownScope, instigator, now))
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
            answer.Readiness = AuthoredEventReadiness::Available;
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
    const Responses* responses = AwakeResponsesOf(recipient);
    if (responses == nullptr)
        return;
    ++Counts.Offered;
    ResponseDefinitions& definitions = Entities.GetResource<ResponseDefinitions>();
    const std::uint64_t now = Host.Clock.GetTickIndex();
    const ResponseSetView set = definitions.Sets.Resolve(responses->Set, Entities);
    const PersistentEntityId source = PersistableRefOf(Entities, place.At.Source).Target;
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
        const EntityId instigator = occurrence->Instigator(set.Compiled[i].InstigatorMember);
        // Cooling is judged now, whenever the event happened.
        if (Cooling(recipient, binding.KeyHash, binding.CooldownScope, instigator, now))
        {
            ++Counts.Gated;
            continue;
        }
        if (IsQueueFull())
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
        Memory->Waiting.push_back(Capture(recipient, *responses, set, i, std::move(occurrence), source,
                                          static_cast<std::int64_t>(announcement.HappenedAt().value_or(now))));
        Remember(recipient);
        ++receipt.Admitted;
        ++Counts.Admitted;
    }
}

WaitingResponse ResponsesSystem::Capture(EntityId recipient, const Responses& responses, const ResponseSetView& set,
                                         std::size_t index, HeldOccurrence occurrence, PersistentEntityId source,
                                         std::int64_t tick) const
{
    const ResponseBindingDesc& binding = set.Bindings[index];
    const EntityId instigator = occurrence->Instigator(set.Compiled[index].InstigatorMember);
    return { .Recipient = recipient,
             .Instigator = instigator,
             .Partition = Entities.GetEntityPartition(recipient),
             .Set = responses.Set,
             .Sequence = binding.Sequence,
             .KeyHash = binding.KeyHash,
             .Tick = tick,
             .Occurrence = std::move(occurrence),
             .Source = source,
             .Slots = SlotsHeldFor(recipient),
             .Assets = { &Entities.GetResource<ResponseDefinitions>().Assets, responses.Set },
             .Binding = static_cast<std::uint8_t>(index),
             .Once = binding.Once,
             .Scope = binding.CooldownScope,
             .CooldownSeconds = binding.CooldownSeconds };
}

bool ResponsesSystem::IsQueueFull() const
{
    return Memory->Waiting.size() >= QueueCapacity
        && static_cast<std::size_t>(std::ranges::count(Memory->Waiting, false, &WaitingResponse::Woken)) >= QueueCapacity;
}

bool ResponsesSystem::SpentThisPass(const WaitingResponse& activation) const
{
    return std::ranges::find(ConsumedThisPass, std::pair{ activation.Recipient, activation.KeyHash })
        != ConsumedThisPass.end();
}

StoragePartitionId ResponsesSystem::PartitionOf(const WaitingResponse& waiting) const
{
    return Entities.IsAlive(waiting.Recipient) ? Entities.GetEntityPartition(waiting.Recipient) : waiting.Partition;
}

bool ResponsesSystem::WentWithItsZone(const WaitingResponse& waiting) const
{
    return waiting.Unloading && !Entities.IsAlive(waiting.Recipient);
}

void ResponsesSystem::TakeLoaded(const FixedLogicContext& ctx, std::vector<WaitingResponse>& out)
{
    ResponseDefinitions& definitions = Entities.GetResource<ResponseDefinitions>();
    std::ranges::stable_sort(Memory->Loaded, {}, &LoadedResponse::Turn);
    std::erase_if(Memory->Loaded, [&](LoadedResponse& loaded) {
        const Responses* responses = ResponsesOf(loaded.Recipient);
        if (responses == nullptr)
            return true;
        if (!ctx.Partitions.Contains(Entities.GetEntityPartition(loaded.Recipient)))
            return false;
        const ResponseSetView set = definitions.Sets.Resolve(responses->Set, Entities);
        const int binding = FindResponseBinding(set.Bindings, loaded.KeyHash);
        if (binding < 0)
            return true;
        AuthoredOccurrence& occurrence = Memory->Recalled.Writable(loaded.Recalled.Occurrence);
        occurrence.At.Source = FindEntity(Entities, loaded.Recalled.Source).Entity;
        for (std::size_t i = 0; i < occurrence.Payload.Size(); ++i)
            occurrence.Payload.Set(i, WithEntitiesHere(occurrence.Payload.At(i), Entities));
        out.push_back(Capture(loaded.Recipient, *responses, set, static_cast<std::size_t>(binding),
                              loaded.Recalled.Occurrence, loaded.Recalled.Source,
                              static_cast<std::int64_t>(ctx.Time.TickIndex + loaded.RemainingTicks) - 1));
        return true;
    });
}

void ResponsesSystem::WakeWaiting(const FixedLogicContext& ctx)
{
    const auto isDue = [&](const WaitingResponse& waiting) {
        return ctx.Partitions.Contains(PartitionOf(waiting)) || WentWithItsZone(waiting);
    };
    if (Memory->Loaded.empty() && std::ranges::none_of(Memory->Asleep, isDue))
        return;
    std::vector<WaitingResponse> woken;
    if (!Memory->Loaded.empty())
        TakeLoaded(ctx, woken);
    for (WaitingResponse& waiting : Memory->Asleep)
        if (isDue(waiting))
            woken.push_back(std::move(waiting));
    std::erase_if(Memory->Asleep, [](const WaitingResponse& waiting) { return !waiting.Occurrence; });
    for (WaitingResponse& waiting : woken)
        waiting.Woken = true;
    Memory->Waiting.insert(Memory->Waiting.begin(), std::make_move_iterator(woken.begin()),
                           std::make_move_iterator(woken.end()));
}

// A recipient that still exists answers from its live state; one that ended
// runs what it captured, unless it went with its zone.
ResponsesSystem::Standing ResponsesSystem::StandingOf(const FixedLogicContext& ctx, const WaitingResponse& activation) const
{
    const AuthoredEventAddress& at = activation.Occurrence->At;
    if (SpentThisPass(activation))
        return Standing::Gated;
    if (Host.Events.Registry().Revision(at.Event) != at.Contract || WentWithItsZone(activation))
        return Standing::Abandoned;
    if (Entities.IsAlive(activation.Recipient))
    {
        const Responses* responses = ResponsesOf(activation.Recipient);
        if (responses == nullptr || responses->Set != activation.Set)
            return Standing::Abandoned;
        if (SwitchedOff(*responses, 1u << activation.Binding))
            return Standing::Gated;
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
    const std::size_t waiting = Memory->Waiting.size();
    for (std::size_t index = 0; index < waiting && spent < Budget; ++index)
    {
        if (Memory->Waiting[index].Tick >= static_cast<std::int64_t>(ctx.Time.TickIndex))
            continue;
        // Taken out: a command may announce, which grows the queue it lives in.
        WaitingResponse activation = std::move(Memory->Waiting[index]);
        if (!ctx.Partitions.Contains(PartitionOf(activation)) && !WentWithItsZone(activation))
        {
            Memory->Asleep.push_back(std::move(activation));
            continue;
        }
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
                                 const WaitingResponse& activation)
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
        if (outcome.Commands.Failed > 0)
            ReportRefusal(world, definitions, activation, sequence, outcome.Commands);
        RecordRun(ctx, activation);
    }
    else
    {
        ++Counts.Gated;
    }
    return std::max<std::size_t>(1, sequence.Table.Steps.size());
}

void ResponsesSystem::RecordRun(FixedLogicContext& ctx, const WaitingResponse& activation)
{
    if (const std::uint64_t cooldown = TicksToCover(activation.CooldownSeconds, ctx.Time.DeltaSeconds); cooldown > 0)
    {
        Memory->Cool(activation.Recipient, { .KeyHash = activation.KeyHash,
                                             .Instigator = HeldBack(activation.Scope, activation.Instigator),
                                             .Until = ctx.Time.TickIndex + cooldown });
        Remember(activation.Recipient);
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
    std::erase_if(Memory->Waiting, [&](const WaitingResponse& activation) {
        if (!activation.Occurrence)
            return true;
        const bool spent = SpentThisPass(activation);
        Counts.Gated += spent ? 1 : 0;
        return spent;
    });
}

void ResponsesSystem::ReportRefusal(World& world, ResponseDefinitions& definitions, const WaitingResponse& activation,
                                    const CompiledVerbSequence& sequence, const LogicFlowOutcome& outcome)
{
    switch (Refusals.Ask({ activation.Recipient.Index, activation.Recipient.Generation, activation.KeyHash,
                           outcome.FirstFailedStep, static_cast<std::uint64_t>(outcome.FirstFailure.Status),
                           outcome.FirstFailure.Detail }))
    {
    case RefusalLog::Verdict::Known: return;
    case RefusalLog::Verdict::Full:
        Log.Warn("responses: {} distinct failed commands were logged; further ones are counted, not logged, until "
                 "a zone detaches",
                 RefusalLog::kKept);
        return;
    case RefusalLog::Verdict::New: break;
    }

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
        Memory->Clear();
        return;
    }
    if (ResponsesComponent == InvalidComponentId)
        return;

    Memory->Tick = static_cast<std::int64_t>(ctx.Time.TickIndex);
    EntitySlotStoreOf(world).Lists().DropUnreferenced();
    // Compile stamps are read once here; every resolve this pass compares against them.
    if (ResponseDefinitions* definitions = world.TryGetResource<ResponseDefinitions>())
    {
        definitions->Sequences.Revalidate(world);
        definitions->Sets.Revalidate(world);
    }
    WakeWaiting(ctx);
    if (!Memory->Waiting.empty())
        RunQueue(ctx);
    ForgetWhatIsOver(ctx.Time.TickIndex);
}

void ResponsesSystem::ZoneResidency(ZoneResidencyContext& ctx)
{
    Dormant.Apply(ctx.Changes);
    for (const ZoneResidencyChange& change : ctx.Changes)
    {
        if (change.Kind != ZoneResidencyChangeKind::Detaching)
            continue;
        Refusals.Clear();
        // Kept until the zone has been captured, with what waits in it.
        for (std::vector<WaitingResponse>* list : { &Memory->Waiting, &Memory->Asleep })
            for (WaitingResponse& waiting : *list)
                waiting.Unloading = waiting.Unloading || PartitionOf(waiting) == change.Partition;
    }
}

void ResponsesSystem::Order(SystemOrder& order)
{
    OrderBeforeCommandsAreApplied(order);
}

void ResponsesSystem::Shutdown()
{
    Receiving.Reset();
    if (ResponseMemory* memory = std::exchange(Memory, nullptr))
        memory->Clear();
}

void ResponsesSystem::RegisterCVars(ConsoleRegistry& console)
{
    RegisterLiveLimit(console, "logic.responses.queue_capacity", QueueCapacity, 65536.0,
                      "How many admitted responses may wait to run. Overflow refuses the occurrence "
                      "rather than dropping one already admitted.",
                      1.0);
    RegisterLiveLimit(console, "logic.responses.command_budget", Budget, 65536.0,
                      "How many response commands run in one tick. Responses past it wait for the next tick, in order.",
                      1.0);
    Refusals.RegisterSwitch(console, "logic.responses.log_refusals",
                            "Log a response command the verb did not accept, with its reason: once per entity, binding, "
                            "command and answer, for the first 256, until a zone detaches. On in development builds.");
}

ResponsesSystem& RegisterResponsesSystem(EngineSchedule& schedule, World& world,
                                         const ResponsesSystem::Services& services, ConsoleRegistry& console,
                                         LoggingProvider& logging)
{
    (void)ResponseDefinitionsOf(world);
    ResponsesSystem& system =
        schedule.Register<ResponsesSystem>(world, services, logging.GetLogger<ResponsesSystem>());

    system.RegisterCVars(console);
    return system;
}
