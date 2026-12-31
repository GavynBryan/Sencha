#include "AbilityPass.h"

#include <authored/AuthoredValueTraits.h>
#include <abilities/AbilityCueLog.h>
#include <abilities/AbilityGrantEntries.h>
#include <abilities/AbilityLeases.h>
#include <abilities/AbilityPredictionJournal.h>
#include <abilities/AbilityRegistry.h>
#include <attributes/AttributeRegistry.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/VerbDispatcher.h>
#include <gameplay_tags/GameplayTagOverflow.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetReplicationComponents.h>
#include <spatial/sight/SightPlacement.h>
#include <time/ActorTimeSystem.h>
#include <world/GravityFrame.h>
#include <world/transform/DerivedTransform.h>

#include <algorithm>
#include <cassert>

namespace
{
bool AsksIfTargetIsLost(const AbilityDefinition& definition, std::uint16_t condition)
{
    const std::uint16_t input = definition.Conditions[condition].Subject.Input;
    return input < definition.Inputs.size() && definition.Inputs[input].Kind == AbilityInputKind::TargetLost;
}

// Which way something falls where a query says `up` is up: as the actor does, to the bit, where their up is the same.
std::optional<GravityFrame> GravityFrameWhereUpIs(const AuthoredValue& up, const GravityFrame& ofActor)
{
    Vec3d direction;
    if (!AuthoredValueTraits<Vec3d>::Decode(up, direction) || direction.SqrMagnitude() == 0.0f)
        return std::nullopt;
    return direction == UpOf(ofActor) ? ofActor : GravityFrameWithUp(direction.Normalized());
}

void WriteHit(AbilityLocalValue& local, std::span<const AuthoredValue> answer, const AbilityHitLayout& hit,
              const GravityFrame& ofActor)
{
    if (answer.size() <= std::max({ hit.Hit, hit.Entity, hit.Point, hit.Normal, hit.Up.value_or(0) }))
        return;
    local.Set = answer[hit.Hit].TryGetBool(local.Hit);
    (void)answer[hit.Entity].TryGetEntity(local.Entity);
    (void)AuthoredValueTraits<Vec3d>::Decode(answer[hit.Point], local.Point);
    (void)AuthoredValueTraits<Vec3d>::Decode(answer[hit.Normal], local.Normal);
    if (hit.Up)
        local.GravityFrame = GravityFrameWhereUpIs(answer[*hit.Up], ofActor);
}

// Its binding hears a press for that long, so the authority may start it as late.
std::uint64_t LastTickToStart(const World& world, const AbilityGrant& grant, const AbilityActivationKey& key)
{
    const AbilityGrantEntries* const entries = world.TryGetResource<AbilityGrantEntries>();
    const AbilityEffectiveBinding* const binding = entries != nullptr ? entries->Binding(grant.Entry) : nullptr;
    return key.CommandTick + (binding != nullptr ? binding->BufferTicks : 0);
}
} // namespace

AbilityPass::AbilityPass(World& world, AbilityPassBuffers& buffers, const AbilityHost& host, const FixedSimTime& now,
                         std::uint32_t stepBudget, std::uint32_t lingerTicks, bool predicting)
    : Entities(world)
    , Host(host)
    , Now(now)
    , StepBudget(std::max<std::uint32_t>(stepBudget, 1))
    , LingerTicks(lingerTicks)
    , Predicting(predicting)
    , Abilities(world.TryGetResource<AbilityRegistry>())
    , TagRegistry(world.TryGetResource<GameplayTagRegistry>())
    , Attributes(world.TryGetResource<AttributeRegistry>())
    , History(world.TryGetResource<AbilityTrace>())
    , Journal(predicting ? world.TryGetResource<AbilityPredictionJournal>() : nullptr)
    , Evaluator(buffers.Evaluator)
    , Scratch(buffers.Scratch)
    , EffectCosts(buffers.EffectCosts)
    , CostArguments(buffers.CostArguments)
    , CostRows(buffers.CostRows)
    , CostRowGroups(buffers.CostRowGroups)
    , CostRowArguments(buffers.CostRowArguments)
    , CostBatches(buffers.CostBatches)
    , CostTranslating(buffers.CostTranslating)
    , Emitted(buffers.Emitted)
    , StartTags(buffers.StartTags)
{
    Emitted.clear();
}

AbilityInputs AbilityPass::InputsOf(const AbilityActor& actor, std::size_t slot,
                                    const AbilityDefinition& definition) const
{
    return AbilityInputs(actor, slot, definition, Now, Admitting, Target, Host.FindHeldPoint);
}

AuthoredReadContext AbilityPass::Reading(const AbilityInputs& inputs) const
{
    return { .Entities = Entities, .Queries = Host.Queries, .Tags = TagRegistry, .Inputs = inputs };
}

bool AbilityPass::Passes(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                        std::uint16_t condition)
{
    const AbilityInputs inputs = InputsOf(actor, slot, definition);
    return Evaluator.Answer(definition.Conditions, condition, Reading(inputs)) == ConditionAnswer::Yes;
}

bool AbilityPass::AllHold(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                          const std::vector<std::uint16_t>& conditions, std::uint16_t& failing)
{
    const AbilityInputs inputs = InputsOf(actor, slot, definition);
    const std::optional<std::uint16_t> unmet =
        Evaluator.FirstUnmet(definition.Conditions, conditions, Reading(inputs));
    failing = unmet.value_or(failing);
    return !unmet;
}

std::uint8_t AbilityPass::NextCueOrdinal(EntityId actor, std::uint64_t activation, std::uint16_t op, EntityId target)
{
    const auto same = [&](const AbilityCueEmission& emitted) {
        return emitted.Actor == actor && emitted.Activation == activation && emitted.Op == op
            && emitted.Target == target;
    };
    auto found = std::ranges::find_if(Emitted, same);
    if (found == Emitted.end())
    {
        Emitted.push_back({ .Actor = actor, .Activation = activation, .Op = op, .Target = target });
        found = Emitted.end() - 1;
    }
    const std::uint8_t ordinal = found->Count;
    found->Count = static_cast<std::uint8_t>(std::min<int>(ordinal + 1, 0xFF));
    return ordinal;
}

const AbilityDefinition* AbilityPass::DefinitionOf(const AbilityRecord& record) const
{
    return Abilities != nullptr ? Abilities->Get(record.Key.Ability) : nullptr;
}

void AbilityPass::Trace(AbilityTraceRecord record)
{
    if (History == nullptr)
        return;
    record.Tick = Now.TickIndex;
    History->Record(record);
}

bool AbilityPass::Live(const AbilityActor& actor, std::size_t slot) const
{
    return actor.Alive() && actor.Record(slot).State == AbilityRecordState::Live;
}

bool AbilityPass::AuthorityRuns(const AbilityActor& actor, const AbilityRecord& guess) const
{
    for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
    {
        const AbilityRecord& record = actor.Record(slot);
        if (!record.Predicted && record.State == AbilityRecordState::Live && record.Identity == guess.Identity)
            return true;
    }
    return false;
}

bool AbilityPass::Runs(const AbilityActor& actor, std::size_t slot) const
{
    return Live(actor, slot) && (!Predicting || actor.Record(slot).Predicted);
}

bool AbilityPass::Predicts(const AbilityDefinition& definition, const AbilityOp& op) const
{
    if (!Predicting)
        return true;
    const VerbRegistry* verbs = Host.Verbs != nullptr ? &Host.Verbs->Registry() : nullptr;
    const VerbDefinition* verb = verbs != nullptr && verbs->IsLive(op.Binding.Verb) ? verbs->Get(op.Binding.Verb) : nullptr;
    if (verb == nullptr)
        return false;
    switch (verb->Prediction)
    {
    case AuthoredPrediction::AuthorityOnly: return false;
    case AuthoredPrediction::Presentation: return definition.Prediction != AbilityPredictionLevel::None;
    case AuthoredPrediction::Simulation: return definition.Prediction == AbilityPredictionLevel::Simulation;
    }
    return false;
}

int AbilityPass::ClaimSlot(const AbilityActor& actor)
{
    // A snapshot rewrites only the authority's slots, so a guess claims among its own.
    const std::size_t first = Predicting ? kAbilityRecordCapacity : 0;
    const std::size_t end = Predicting ? kAbilitySlotCapacity : kAbilityRecordCapacity;
    ActiveAbilities& active = actor.Active();
    int free = -1;
    int oldest = -1;
    for (std::size_t i = first; i < end; ++i)
    {
        const AbilityRecord& record = actor.Record(i);
        if (record.State == AbilityRecordState::Free && free < 0)
            free = static_cast<int>(i);
        else if (record.State == AbilityRecordState::Lingering && !(Predicting && AuthorityRuns(actor, record))
                 && (oldest < 0 || record.Sequence < actor.Record(oldest).Sequence))
            oldest = static_cast<int>(i);
    }
    if (free >= 0)
        return free;
    if (oldest >= 0)
        ++active.Evicted;
    return oldest;
}

AbilityRefusal AbilityPass::RoomToRun(const AbilityActor& actor, AbilityId ability,
                                      const AbilityDefinition& definition) const
{
    std::size_t live = 0;
    std::size_t instances = 0;
    const ActiveAbilities& active = actor.Active();
    for (std::size_t i = 0; i < kAbilitySlotCapacity; ++i)
    {
        const AbilityRecord& record = actor.Record(i);
        if (record.State != AbilityRecordState::Live || IsAbilityRecordShadowed(active, *actor.Activations, i))
            continue;
        ++live;
        instances += record.Key.Ability == ability ? 1 : 0;
    }
    if (instances >= definition.Instances)
        return AbilityRefusal::Instances;
    return live >= kAbilityLiveRecordCapacity ? AbilityRefusal::Capacity : AbilityRefusal::None;
}

AbilityRefusal AbilityPass::CanActivate(const AbilityActor& actor, const AbilityGrant& grant, std::uint16_t& failing)
{
    failing = kAbilityNoCondition;
    Admitting = grant;
    const AbilityDefinition* definition = Abilities != nullptr ? Abilities->Get(grant.Ability) : nullptr;
    if (definition == nullptr || definition->Phases.empty())
        return AbilityRefusal::Undefined;
    if (IsActorStopped(Entities, actor.Entity))
        return AbilityRefusal::Stopped;
    if (!AllHold(actor, kAbilitySlotCapacity, *definition, definition->Activation, failing))
        return AbilityRefusal::ActivationFailed;

    if (const AbilityRefusal refusal = RoomToRun(actor, grant.Ability, *definition); refusal != AbilityRefusal::None)
        return refusal;

    const bool cooldown = definition->Cooldown && definition->Cooldown->Start == AbilityCooldownStart::OnStart;
    const bool costed = definition->StartGroups != 0 || cooldown;
    if (costed
        && !CheckCosts(actor, kAbilitySlotCapacity, *definition, definition->StartGroups, cooldown,
                        ResolvePersistableRef(Entities, grant.Source)).Paid)
        return AbilityRefusal::CostFailed;
    if (!StartTagsFit(actor, *definition, cooldown, costed))
        return AbilityRefusal::TagsFull;
    return AbilityRefusal::None;
}

AbilityStart AbilityPass::Refuse(EntityId actor, const AbilityActivationKey& key, AbilityRefusal refusal,
                                 std::uint16_t failing)
{
    // A press that waits is refused each tick: its first refusal is the one to read.
    if (key.CommandTick == Tick())
        Trace({ .Actor = actor, .Key = key, .Event = AbilityTraceEvent::Refused, .Refusal = refusal, .Element = failing });
    return { .Refusal = refusal };
}

AbilityStart AbilityPass::TryStart(const AbilityActor& actor, const AbilityGrant& grant, AbilityActivationKey key,
                                   std::uint8_t triggerAction, EntityId instigator)
{
    if (Predicting && Abilities != nullptr && Abilities->Get(grant.Ability) != nullptr
        && Abilities->Get(grant.Ability)->Prediction == AbilityPredictionLevel::None)
        return {};
    std::uint16_t failing = kAbilityNoCondition;
    if (const AbilityRefusal refusal = CanActivate(actor, grant, failing); refusal != AbilityRefusal::None)
        return Refuse(actor.Entity, key, refusal, failing);
    if (Predicting && (Journal == nullptr || Journal->Full()))
        return Refuse(actor.Entity, key, AbilityRefusal::PredictionFull);
    const int claimed = ClaimSlot(actor);
    if (claimed < 0)
        return Refuse(actor.Entity, key, AbilityRefusal::Capacity);
    const auto slot = static_cast<std::size_t>(claimed);
    const AbilityDefinition& definition = *Abilities->Get(grant.Ability);

    ActiveAbilities& active = actor.Active();
    AbilityRecord& record = actor.Activations->Claim(active, slot, actor.Entity).Record;
    record.Key = key;
    record.Grant = grant.Id;
    record.State = AbilityRecordState::Live;
    record.Revision = Abilities->Revision(grant.Ability);
    record.TriggerAction = triggerAction;
    record.TriggerSource = actor.Source;
    record.Instigator = instigator.IsValid() ? instigator : actor.Entity;
    record.Sequence = active.NextSequence++;
    record.Identity = AbilityActivationIdentity(key, Abilities->WireKey(key.Ability), grant.Id);
    record.Predicted = Predicting;
    if (Predicting)
    {
        [[maybe_unused]] const bool tracked =
            Journal->Track(actor.Entity, record, actor.Locals(slot), LastTickToStart(Entities, grant, key));
        assert(tracked && "the journal had room when the start was admitted");
    }

    if (!Commit(actor, slot, definition, definition.StartGroups).Paid)
    {
        End(actor, slot, AbilityEndReason::CommitFailed);
        return { .Refusal = AbilityRefusal::CostFailed };
    }
    if (definition.Cooldown && definition.Cooldown->Start == AbilityCooldownStart::OnStart)
        StartCooldown(actor, slot, definition);

    if (GameplayTagContainer* tags = Predicting ? nullptr : actor.Tags())
    {
        AbilityRecord& granted = actor.Record(slot);
        for (GameplayTagId tag : definition.OwnedTags)
        {
            if (tags->Grant(tag) == GameplayTagWrite::Full)
            {
                NoteGameplayTagOverflow(Entities, actor.Entity, tag);
                continue;
            }
            granted.OwnedTags[granted.OwnedTagCount++] = tag;
        }
    }
    Trace({ .Actor = actor.Entity, .Key = key, .Event = AbilityTraceEvent::Started });

    for (std::size_t other = 0; other < kAbilitySlotCapacity && !definition.CancelTags.empty(); ++other)
    {
        if (other == slot || !Runs(actor, other))
            continue;
        const AbilityDefinition* running = DefinitionOf(actor.Record(other));
        if (running == nullptr || TagRegistry == nullptr)
            continue;
        const bool cancelled = std::ranges::any_of(running->OwnedTags, [&](GameplayTagId owned) {
            return std::ranges::any_of(definition.CancelTags, [&](GameplayTagId cancel) {
                return owned == cancel || TagRegistry->IsDescendantOf(owned, cancel);
            });
        });
        if (cancelled)
            End(actor, other, AbilityEndReason::CancelledByAbility);
    }

    EnterPhase(actor, slot, definition, 0);
    Run(actor, slot);
    return { .Slot = claimed };
}

void AbilityPass::EnterPhase(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                             std::uint8_t phase)
{
    const AbilityPhase& entered = definition.Phases[phase];
    AbilityRecord& record = actor.Record(slot);
    record.Phase = phase;
    record.PhaseStart = AbilityClock(actor, entered.Domain, Now);
    record.Pulse = 0;
    record.NextPulse = entered.PulseFirstOnEntry ? 0 : entered.PulseEvery;
    if (!entered.Present.empty())
        record.PhaseGravityFrame = GravityFrameForEffect(GravityFrameOfRoot(Entities, actor.Entity));

    if (!RunOps(actor, slot, definition, entered.Hold) || !RunOps(actor, slot, definition, entered.Enter))
        return;
    if (entered.Pulses && entered.PulseFirstOnEntry)
        Pulse(actor, slot, definition);
}

void AbilityPass::LeavePhase(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                             bool runExit)
{
    if (runExit && !RunOps(actor, slot, definition, definition.Phases[actor.Record(slot).Phase].Exit))
        return;
    ReleasePhaseAbilityLeases(Host.Verbs, actor.Entity, actor.Record(slot), definition, Now.TickIndex);
}

void AbilityPass::ReleaseLeases(const AbilityActor& actor, std::size_t slot)
{
    ReleaseAbilityLeases(Host.Verbs, actor.Entity, actor.Record(slot), Now.TickIndex);
}

void AbilityPass::Pulse(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition)
{
    const AbilityPhase& phase = definition.Phases[actor.Record(slot).Phase];
    if (!RunOps(actor, slot, definition, phase.PulseOps))
        return;
    AbilityRecord& record = actor.Record(slot);
    ++record.Pulse;
    record.NextPulse += phase.PulseEvery;
}

bool AbilityPass::HoldsCompleted(const AbilityActor& actor, std::size_t slot)
{
    if (Host.Verbs == nullptr)
        return false;
    const VerbRegistry& verbs = Host.Verbs->Registry();
    const AbilityRecord& record = actor.Record(slot);
    const AbilityDefinition* definition = DefinitionOf(record);
    if (definition == nullptr)
        return false;
    const std::vector<std::uint16_t>& phaseHolds = definition->Phases[record.Phase].Hold;
    bool completing = false;
    const LeaseKeys keys = AbilityLeaseKeys(actor.Entity, record);
    for (const HeldLease& held : Host.Verbs->LeasesUnder(keys))
    {
        // A hold kept from an earlier phase says nothing about this one.
        if (std::ranges::find(phaseHolds, keys.NumberOf(held.Owner)) == phaseHolds.end())
            continue;
        if (!verbs.IsLive(held.Lease) || !verbs.Get(held.Lease)->Completes)
            continue;
        completing = true;
        if (Host.Verbs->StandingOf(Entities, held.Lease, held.Owner) == LeaseStanding::Held)
            return false;
    }
    return completing;
}

void AbilityPass::Run(const AbilityActor& actor, std::size_t slot)
{
    std::uint32_t steps = 0;
    while (Live(actor, slot))
    {
        const AbilityDefinition* definition = DefinitionOf(actor.Record(slot));
        if (definition == nullptr)
            return;
        const AbilityPhase& phase = definition->Phases[actor.Record(slot).Phase];
        const std::uint64_t ticks = AbilityPhaseTicks(actor, actor.Record(slot), *definition, Now);

        const AbilityTransition* chosen = nullptr;
        std::uint16_t chosenIndex = 0;
        for (std::size_t t = 0; t < phase.Then.size() && chosen == nullptr; ++t)
        {
            const AbilityTransition& transition = phase.Then[t];
            const bool triggered = transition.Trigger == AbilityTransitionTrigger::Immediate
                || (transition.Trigger == AbilityTransitionTrigger::Release && actor.Record(slot).Released)
                || (transition.Trigger == AbilityTransitionTrigger::Timeout && ticks >= transition.Ticks)
                || (transition.Trigger == AbilityTransitionTrigger::Complete && HoldsCompleted(actor, slot));
            if (!triggered)
                continue;
            if (transition.When != kAbilityNoCondition && !Passes(actor, slot, *definition, transition.When))
                continue;
            chosen = &transition;
            chosenIndex = static_cast<std::uint16_t>(t);
        }
        if (chosen == nullptr)
            return;
        if (++steps > StepBudget)
        {
            End(actor, slot, AbilityEndReason::StepBudget, chosenIndex);
            return;
        }
        Trace({ .Actor = actor.Entity, .Key = actor.Record(slot).Key, .Event = AbilityTraceEvent::Transition,
                .Phase = chosen->To, .Element = chosenIndex });
        const std::uint8_t to = chosen->To;
        LeavePhase(actor, slot, *definition, true);
        if (!Live(actor, slot))
            return;
        if (to == kAbilityEndPhase)
        {
            End(actor, slot, AbilityEndReason::Completed);
            return;
        }
        EnterPhase(actor, slot, *definition, to);
    }
}

void AbilityPass::End(const AbilityActor& actor, std::size_t slot, AbilityEndReason reason, std::uint16_t element)
{
    if (!Live(actor, slot))
        return;
    const AbilityDefinition* definition = DefinitionOf(actor.Record(slot));
    // Exit ops never run on an End; the leases still go.
    ReleaseLeases(actor, slot);
    if (GameplayTagContainer* tags = actor.Tags())
    {
        const AbilityRecord& record = actor.Record(slot);
        for (std::uint8_t i = 0; i < record.OwnedTagCount; ++i)
            tags->Revoke(record.OwnedTags[i]);
    }
    if (definition != nullptr && definition->Cooldown && definition->Cooldown->Start == AbilityCooldownStart::OnEnd
        && !actor.Record(slot).CooldownStarted)
        StartCooldown(actor, slot, *definition);

    AbilityRecord& record = actor.Record(slot);
    record.OwnedTagCount = 0;
    record.State = AbilityRecordState::Lingering;
    record.EndReason = reason;
    record.EndElement = element;
    record.EndTick = Now.TickIndex;
    Trace({ .Actor = actor.Entity, .Key = record.Key, .Event = AbilityTraceEvent::Ended, .EndReason = reason,
            .Phase = record.Phase, .Element = element });
}

AbilityCuePlace AbilityPass::PlaceOf(const AbilityActor& actor, std::size_t slot, const AbilityOp& op,
                                     const AbilityInputs& inputs)
{
    AbilityCuePlace place;
    const std::optional<GravityFrame> there = op.At ? inputs.GravityFrameOfPlace(*op.At) : std::nullopt;
    place.GravityFrame = GravityFrameForEffect(there ? *there : GravityFrameOfRoot(Entities, actor.Entity));
    if (op.AtHit != kAbilityNoLocal)
    {
        const AbilityLocalValue& hit = actor.Locals(slot).Values[op.AtHit];
        place.Point = hit.Point;
        place.Normal = hit.Normal;
        place.Target = hit.Entity;
    }
    else if (op.At && Evaluator.Read(*op.At, Reading(inputs), Scratch))
        (void)AuthoredValueTraits<Vec3d>::Decode(Scratch, place.Point);
    return place;
}

bool AbilityPass::RunOps(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                         const std::vector<std::uint16_t>& ops)
{
    NoteCueTargets(actor, slot, definition);
    for (const std::uint16_t op : ops)
        if (!RunOp(actor, slot, definition, op) || !Live(actor, slot))
            return false;
    return Live(actor, slot);
}

bool AbilityPass::RunOp(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                        std::uint16_t index)
{
    const AbilityOp& op = definition.Ops[index];
    if (actor.Record(slot).Pulse % op.EveryPulses != 0)
        return true;
    const AbilityActivationKey key = actor.Record(slot).Key;
    if (op.Targets == kAbilityNoLocal)
    {
        if (op.When != kAbilityNoCondition && !Passes(actor, slot, definition, op.When))
        {
            Trace({ .Actor = actor.Entity, .Key = key, .Event = AbilityTraceEvent::Skipped, .Element = index });
            return true;
        }
        return Operate(actor, slot, definition, index);
    }

    // Copied: an element's operation may write the list it came from.
    const AbilityRecordLocals& locals = actor.Locals(slot);
    EntityId targets[kAbilityEntityListCapacity];
    const std::uint8_t count = locals.Values[op.Targets].Set ? locals.EntityCount : 0;
    std::copy_n(locals.Entities, count, targets);
    for (std::uint8_t i = 0; i < count; ++i)
    {
        Target = targets[i];
        const bool placeIsKept = op.Kind == AbilityOpKind::Cue && NotedCueTarget(Target) != nullptr;
        const bool stale = !Entities.IsAlive(Target) && !placeIsKept;
        if (stale || (op.When != kAbilityNoCondition && !Passes(actor, slot, definition, op.When)))
        {
            Trace({ .Actor = actor.Entity, .Key = key, .Event = AbilityTraceEvent::Skipped,
                    .Answer = stale ? VerbAdmission::UnresolvedReference : VerbAdmission::Accepted, .Element = index });
            continue;
        }
        if (!Operate(actor, slot, definition, index))
        {
            Target = EntityId{};
            return false;
        }
    }
    Target = EntityId{};
    return true;
}

// False once the activation has ended, as it does for `refused` when it needed `answer` to be accepted.
bool AbilityPass::GoesOnAfter(const AbilityActor& actor, std::size_t slot, VerbAnswer answer,
                              AbilityEndReason refused, std::uint16_t index)
{
    if (!Live(actor, slot))
        return false;
    if (answer.Accepted())
        return true;
    End(actor, slot, refused, index);
    return false;
}

VerbAnswer AbilityPass::AcquireHold(const AbilityActor& actor, std::size_t slot, const AbilityOp& op,
                                    const AuthoredReadContext& reading, std::uint16_t index)
{
    if (Host.Verbs == nullptr)
        return VerbAdmission::Unavailable;
    const AbilityRecord& record = actor.Record(slot);
    const VerbInvocationSource source{ .Producer = actor.Entity, .Instigator = record.Instigator, .Tick = Now.TickIndex };
    return Evaluator.AcquireLease(*Host.Verbs, op.Binding, op.Inputs, reading,
                                  AbilityLeaseKeys(actor.Entity, record).Owner(index), source);
}

Vec3d AbilityPass::GiveCue(const AbilityActor& actor, std::size_t slot, const AbilityOp& op,
                           const AbilityInputs& inputs, std::uint16_t index)
{
    AbilityRecord& running = actor.Record(slot);
    if (op.Targets != kAbilityNoLocal)
    {
        const AbilityCueTarget target = Entities.IsAlive(Target) ? CueTargetOf(Target) : *NotedCueTarget(Target);
        const AbilityCuePlace place = op.At ? PlaceOf(actor, slot, op, inputs) : target.Place;
        LogCue(actor, running, index, op.Cue, place, target);
        return place.Point;
    }
    const AbilityCuePlace place = PlaceOf(actor, slot, op, inputs);
    if (op.PulseCue != kAbilityNoPulseCue)
        GivePulseCue(running, op, place);
    else
        LogCue(actor, running, index, op.Cue, place, {});
    return place.Point;
}

void AbilityPass::LogCue(const AbilityActor& actor, const AbilityRecord& record, std::uint16_t op, GameplayTagId cue,
                         const AbilityCuePlace& place, const AbilityCueTarget& target)
{
    AbilityCueLog* const log = Predicting ? &Entities.TryGet<AbilityPredictedCues>(actor.Entity)->Log
                                          : Entities.TryGet<AbilityCueLog>(actor.Entity);
    if (log == nullptr)
        return;
    // Those with no name on another machine cannot be told apart there, so they are counted together.
    const EntityId counted = target.IsReplicated ? target.Place.Target : EntityId{};
    (void)AppendAbilityCue(*log, place.GravityFrame,
                           { .Cue = cue, .Activation = record.Identity, .Op = op, .Tick = Now.TickIndex,
                             .Point = place.Point, .Normal = place.Normal, .Target = target.Place.Target,
                             .TargetName = target.Name,
                             .Ordinal = NextCueOrdinal(actor.Entity, record.Identity, op, counted) });
}

AbilityCueTarget AbilityPass::CueTargetOf(EntityId entity) const
{
    const Vec3d point =
        SightTargetPointOf(Entities, entity).value_or(ComposeWorldTransform(Entities, entity).Position);
    return { .Place = { .Point = point, .Target = entity,
                        .GravityFrame = GravityFrameForEffect(GravityFrameOfRoot(Entities, entity)) },
             .Name = Host.NameOnTheWire ? Host.NameOnTheWire(entity) : 0,
             .IsReplicated = ::IsReplicated(Entities, entity) };
}

void AbilityPass::NoteCueTargets(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition)
{
    if (!definition.GivesCuesAtTargets)
        return;
    const std::uint64_t activation = actor.Record(slot).Identity;
    const AbilityRecordLocals& locals = actor.Locals(slot);
    for (std::size_t i = 0; i < Noted.size(); ++i)
    {
        const EntityId entity = i < locals.EntityCount ? locals.Entities[i] : EntityId{};
        const bool wasNoted = NotedOf == activation && Noted[i].Place.Target == entity;
        if (Entities.IsAlive(entity))
            Noted[i] = CueTargetOf(entity);
        else if (!wasNoted)
            Noted[i] = {};
    }
    NotedOf = activation;
}

const AbilityCueTarget* AbilityPass::NotedCueTarget(EntityId entity) const
{
    const auto noted =
        std::ranges::find(Noted, entity, [](const AbilityCueTarget& target) { return target.Place.Target; });
    return entity.IsValid() && noted != Noted.end() ? &*noted : nullptr;
}

void AbilityPass::GivePulseCue(AbilityRecord& record, const AbilityOp& op, const AbilityCuePlace& place)
{
    AbilityPulseCues& given = record.PulseCues;
    if (given.Phase != record.Phase)
    {
        given.Phase = record.Phase;
        ++given.PhaseChanges;
        for (AbilityPulseCue& cue : given.Cues)
            cue.Given = 0;
    }
    given.LatestCue = op.PulseCue;
    AbilityPulseCue& cue = given.Cues[op.PulseCue];
    cue.Place = place;
    ++cue.Given;
}

bool AbilityPass::Operate(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                          std::uint16_t index)
{
    const AbilityOp& op = definition.Ops[index];
    const AbilityRecord& record = actor.Record(slot);
    const AbilityActivationKey key = record.Key;
    const VerbInvocationSource source{ .Producer = actor.Entity, .Instigator = record.Instigator, .Tick = Now.TickIndex };
    AbilityTraceRecord traced{ .Actor = actor.Entity, .Key = key, .Event = AbilityTraceEvent::Operated,
                               .Phase = record.Phase, .Element = index };

    const AbilityInputs inputs = InputsOf(actor, slot, definition);
    const AuthoredReadContext reading = Reading(inputs);

    if ((op.Kind == AbilityOpKind::Invoke || op.Kind == AbilityOpKind::Lease) && !Predicts(definition, op))
    {
        traced.Event = AbilityTraceEvent::Skipped;
        traced.Answer = VerbAdmission::Refused;
        Trace(traced);
        return true;
    }

    switch (op.Kind)
    {
    case AbilityOpKind::Invoke:
        traced.Answer = Host.Verbs != nullptr
            ? Evaluator.Invoke(*Host.Verbs, op.Binding, op.Inputs, reading, source)
            : VerbAnswer(VerbAdmission::Unavailable);
        Trace(traced);
        return GoesOnAfter(actor, slot, op.EndsOnFail ? traced.Answer : VerbAnswer{}, AbilityEndReason::InvokeRefused,
                           index);
    case AbilityOpKind::Lease:
        traced.Answer = AcquireHold(actor, slot, op, reading, index);
        Trace(traced);
        return GoesOnAfter(actor, slot, traced.Answer, AbilityEndReason::LeaseRefused, index);
    case AbilityOpKind::Query:
    {
        const bool answered = Evaluator.Read(op.From, reading, Scratch);
        Write(actor, slot, definition, op, answered ? &Scratch : nullptr, std::nullopt);
        traced.Answer = answered ? VerbAdmission::Accepted : VerbAdmission::Unavailable;
        Trace(traced);
        return Live(actor, slot);
    }
    case AbilityOpKind::Set:
        Write(actor, slot, definition, op, Evaluator.Read(op.From, reading, Scratch) ? &Scratch : nullptr,
              inputs.GravityFrameOfPlace(op.From));
        return true;
    case AbilityOpKind::Commit:
        if (Commit(actor, slot, definition, op.Groups).Paid || !op.EndsOnFail)
            return Live(actor, slot);
        End(actor, slot, AbilityEndReason::CommitFailed, index);
        return false;
    case AbilityOpKind::Cue:
        traced.Event = AbilityTraceEvent::Cue;
        traced.Cue = op.Cue;
        traced.At = GiveCue(actor, slot, op, inputs, index);
        Trace(traced);
        return true;
    }
    return true;
}

void AbilityPass::Write(const AbilityActor& actor, std::size_t slot, const AbilityDefinition& definition,
                        const AbilityOp& op, const AuthoredValue* found, const std::optional<GravityFrame>& atPlace)
{
    if (op.Local == kAbilityNoLocal)
        return;
    AbilityRecordLocals& locals = actor.Locals(slot);
    AbilityLocalValue& value = locals.Values[op.Local];
    value = AbilityLocalValue{};
    const AbilityLocalType type = definition.Locals[op.Local].Type;
    if (type == AbilityLocalType::Entities)
        locals.EntityCount = 0;
    if (found == nullptr)
        return;
    const AuthoredValue& answer = *found;

    bool truth = false;
    std::int64_t whole = 0;
    switch (type)
    {
    case AbilityLocalType::Bool:
        value.Set = answer.TryGetBool(truth);
        value.Number = truth ? 1.0 : 0.0;
        break;
    case AbilityLocalType::Int:
    case AbilityLocalType::Float:
        if (answer.TryGetInt(whole))
        {
            value.Number = static_cast<double>(whole);
            value.Set = true;
        }
        else
            value.Set = answer.TryGetFloat(value.Number);
        break;
    case AbilityLocalType::Vec3:
        value.Set = AuthoredValueTraits<Vec3d>::Decode(answer, value.Point);
        value.GravityFrame = atPlace;
        break;
    case AbilityLocalType::Entity:
        value.Set = answer.TryGetEntity(value.Entity);
        break;
    case AbilityLocalType::Hit:
        WriteHit(value, answer.Children(), op.HitFields, GravityFrameOfRoot(Entities, actor.Entity));
        break;
    case AbilityLocalType::Entities:
        for (const AuthoredValue& element : answer.Children())
        {
            if (locals.EntityCount == kAbilityEntityListCapacity)
                break;
            EntityId entity;
            if (element.TryGetEntity(entity))
                locals.Entities[locals.EntityCount++] = entity;
        }
        value.Set = true;
        NoteCueTargets(actor, slot, definition);
        break;
    }
}

void AbilityPass::Sweep(const AbilityActor& actor)
{
    // Not inside End: the grant table must not shift under a pass walking it.
    const auto runsThrough = [&](AbilityGrantId grant) {
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
            if (const AbilityRecord& record = actor.Record(slot);
                record.State == AbilityRecordState::Live && record.Grant == grant)
                return true;
        return false;
    };
    if (const AbilityGrants* row = Predicting ? nullptr : actor.GrantRow(); row != nullptr && row->Transient > 0)
    {
        std::span<const AbilityGrant> grants = actor.Grants();
        for (std::size_t i = grants.size(); i-- > 0;)
        {
            const AbilityGrant grant = grants[i];
            if (grant.Kind != AbilityGrantKind::Transient || runsThrough(grant.Id))
                continue;
            (void)RevokeAbilityGrant(Entities, actor.Entity, grant.Id);
            grants = actor.Grants();
        }
    }
    for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
    {
        if (!Runs(actor, slot))
            continue;
        AbilityRecord& record = actor.Record(slot);
        const AbilityDefinition* definition = DefinitionOf(record);
        if (definition == nullptr)
        {
            End(actor, slot, AbilityEndReason::HotReload);
            continue;
        }
        if (record.Revision != Abilities->Revision(record.Key.Ability))
        {
            if (definition->CancelOnReload || record.Phase >= definition->Phases.size())
            {
                End(actor, slot, AbilityEndReason::HotReload);
                continue;
            }
            record.Revision = Abilities->Revision(record.Key.Ability);
        }
        if (actor.Grant(record.Grant) == nullptr)
        {
            End(actor, slot, AbilityEndReason::GrantRevoked);
            continue;
        }
        if (record.TriggerAction != kAbilityNoTrigger && record.TriggerSource != actor.Source)
        {
            End(actor, slot, AbilityEndReason::InputLost);
            continue;
        }
        std::uint16_t failing = kAbilityNoCondition;
        if (!AllHold(actor, slot, *definition, definition->Continuation, failing)
            || !AllHold(actor, slot, *definition, definition->Phases[record.Phase].Continue, failing))
        {
            End(actor, slot, AbilityEndReason::ContinuationFailed, failing);
            continue;
        }
        for (const std::uint16_t trigger : definition->CancelOn)
        {
            if (Passes(actor, slot, *definition, trigger))
            {
                const bool lost = AsksIfTargetIsLost(*definition, trigger);
                End(actor, slot, lost ? AbilityEndReason::TargetLost : AbilityEndReason::CancelTriggered, trigger);
                break;
            }
        }
    }
}

void AbilityPass::Advance(const AbilityActor& actor)
{
    for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
    {
        if (!Runs(actor, slot))
            continue;
        const AbilityDefinition* definition = DefinitionOf(actor.Record(slot));
        if (definition == nullptr)
            continue;
        const AbilityPhase& phase = definition->Phases[actor.Record(slot).Phase];
        for (std::uint32_t pulses = 0; phase.Pulses && pulses < StepBudget && Live(actor, slot)
             && AbilityPhaseTicks(actor, actor.Record(slot), *definition, Now) >= actor.Record(slot).NextPulse;
             ++pulses)
            Pulse(actor, slot, *definition);
        Run(actor, slot);
    }
}

void AbilityPass::Linger(const AbilityActor& actor)
{
    for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
    {
        AbilityRecord& record = actor.Record(slot);
        if (record.State == AbilityRecordState::Lingering && (!Predicting || (record.Predicted && !AuthorityRuns(actor, record)))
            && Now.TickIndex >= record.EndTick + LingerTicks)
            actor.Activations->Free(actor.Active(), slot);
    }
}
