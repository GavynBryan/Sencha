#include <effects/EffectSystem.h>

#include "AttributeWatch.h"
#include "EffectPassState.h"

#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeResolve.h>
#include <attributes/AttributeSet.h>
#include <effects/ActiveEffect.h>
#include <effects/EffectApplicationLog.h>
#include <effects/EffectDefinition.h>
#include <effects/EffectRegistry.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagOverflow.h>
#include <gameplay_tags/GameplayTagQuery.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <world/identity/PersistentEntityIndex.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>
#include <world/SimulationAuthority.h>

#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
void RecordOverrideTie(World& world, const EffectOverrideTie& tie)
{
    EffectOverrideTies& ties = world.HasResource<EffectOverrideTies>() ? world.GetResource<EffectOverrideTies>()
                                                                        : world.AddResource<EffectOverrideTies>();
    if (std::ranges::find(ties.Seen, tie) == ties.Seen.end())
        ties.Seen.push_back(tie);
}

std::uint32_t TicksFor(float seconds, double tickSeconds)
{
    if (!(tickSeconds > 0.0))
        return 1;
    const long long ticks = std::llround(static_cast<double>(seconds) / tickSeconds);
    return static_cast<std::uint32_t>(std::max(1LL, ticks));
}

void ApplyModifier(float& value, ModifierOp op, float magnitude)
{
    switch (op)
    {
    case ModifierOp::Add: value += magnitude; break;
    case ModifierOp::Multiply: value *= magnitude; break;
    case ModifierOp::Override: value = magnitude; break;
    }
}

// What one Base application changes, for the World's application log when it has one.
struct BaseApplication
{
    EntityId Target;
    EffectId Effect;
    const EffectSource* Source = nullptr;
};

void ResolveTargets(World& world, std::span<const EntityId> sortedTargets);

void NoteUnresolved(World& world, EntityId target)
{
    std::vector<EntityId>& unresolved = PassStateOf(world).Unresolved;
    if (unresolved.empty() || unresolved.back() != target)
        unresolved.push_back(target);
}

// A NaN put no value at all, so the Base it replaced stands.
void RefuseNanWrites(EffectPassState& state, AttributeSet& set, const float (&before)[AttributeSet::Capacity])
{
    for (int i = 0; i < set.Count; ++i)
        if (std::isnan(set.Base[i]) && !std::isnan(before[i]))
        {
            set.Base[i] = before[i];
            ++state.NanWritesRefused;
        }
}

// Whether a write could move another attribute's limits, or its own.
bool WritesLimitedAttribute(const AttributeRegistry& registry, const EffectDefinition& def)
{
    return std::ranges::any_of(def.Modifiers, [&](const EffectModifier& m) {
        return registry.Bounds(m.Attr).IsSet() || registry.BoundsAnother(m.Attr);
    });
}

void NoteCauses(World& world, const BaseApplication& application, const AttributeSet& set,
                const float (&before)[AttributeSet::Capacity], const AttributeRegistry& registry)
{
    EffectPassState& state = PassStateOf(world);
    const EntityId instigator = application.Source != nullptr ? application.Source->Instigator : EntityId{};
    for (int i = 0; i < set.Count; ++i)
    {
        const float after = set.Base[i];
        if (std::isnan(after) || std::isnan(before[i]) || after == before[i] || registry.Thresholds(set.Ids[i]).empty())
            continue;
        NoteCause(state, { .Target = application.Target, .Attribute = set.Ids[i], .Instigator = instigator,
                           .Lowered = after < before[i] });
    }
}

void ClampToLimits(World& world, EntityId target, AttributeSet& set, const EffectDefinition& def,
                   const AttributeRegistry& registry)
{
    for (int i = 0; i < set.Count; ++i)
        set.Base[i] = registry.Clamp(set.Ids[i], set.Base[i]);
    // Against what bounds it now, with this application's own changes, so
    // overheal never stays in Base to absorb a later hit. A client keeps the rest
    // for the authority's word.
    if (IsSimulationAuthority(world) && WritesLimitedAttribute(registry, def))
        ResolveTargets(world, std::span(&target, 1));
}

void ApplyModifiersToBase(
    World& world,
    const BaseApplication& application,
    AttributeSet& set,
    const EffectDefinition& def,
    float scale,
    const AttributeRegistry* attrReg)
{
    EffectApplicationLog* log = world.TryGetResource<EffectApplicationLog>();
    if (log != nullptr)
    {
        log->Begin(application.Target, application.Effect,
                   application.Source != nullptr ? *application.Source : EffectSource{}, scale);
        for (const EffectModifier& m : def.Modifiers)
            if (set.Has(m.Attr))
                log->Note(m.Attr, set.GetBase(m.Attr));
    }
    const bool watched = attrReg != nullptr && attrReg->WatchesThresholds();
    if (watched)
        SeedAttributeWatch(world, application.Target, set, *attrReg);
    float before[AttributeSet::Capacity];
    std::copy_n(set.Base, set.Count, before);

    for (ModifierOp op : { ModifierOp::Add, ModifierOp::Multiply, ModifierOp::Override })
        for (const EffectModifier& m : def.Modifiers)
            if (m.Op == op)
                if (float* b = set.BasePtr(m.Attr)) ApplyModifier(*b, op, m.Magnitude * scale);
    RefuseNanWrites(PassStateOf(world), set, before);

    // From what the modifiers did, before a limit this write only exposed.
    if (watched)
        NoteCauses(world, application, set, before, *attrReg);
    if (attrReg != nullptr)
        ClampToLimits(world, application.Target, set, def, *attrReg);
    NoteUnresolved(world, application.Target);
    if (log != nullptr)
        log->Settle(set);
}

bool TargetIsActive(const World& world, EntityId target, const StoragePartitionSet* partitions)
{
    return partitions == nullptr || partitions->Contains(world.GetEntityPartition(target));
}

void EndEffect(World& world, EntityId effect)
{
    const ActiveEffect* ae = std::as_const(world).TryGet<ActiveEffect>(effect);
    if (ae == nullptr)
        return;
    if (GameplayTagContainer* tags = world.TryGet<GameplayTagContainer>(ae->Target))
        for (std::uint8_t i = 0; i < ae->GrantedTagCount; ++i)
            tags->Revoke(ae->GrantedTags[i]);
    if (world.IsRegistered<ActorTimeLeases>())
        if (ActorTimeLeases* leases = world.TryGet<ActorTimeLeases>(ae->Target))
            DisownActorTimeLeases(*leases, LeaseOwner{ .Entity = effect });
    NoteUnresolved(world, ae->Target);
    world.DestroyEntity(effect);
}

void EndCollected(World& world, std::vector<EntityId>& ending)
{
    for (EntityId effect : ending)
        EndEffect(world, effect);
    ending.clear();
}

// In application order, once what expired this pass has ended.
void ApplyPulses(World& world, std::vector<EffectPassState::Pulse>& pulses)
{
    const EffectRegistry* effects = std::as_const(world).TryGetResource<EffectRegistry>();
    const AttributeRegistry* attributes = std::as_const(world).TryGetResource<AttributeRegistry>();
    std::ranges::stable_sort(pulses, {}, &EffectPassState::Pulse::Sequence);
    for (const EffectPassState::Pulse& pulse : pulses)
    {
        const EffectDefinition* def = effects != nullptr ? effects->Get(pulse.Def) : nullptr;
        AttributeSet* set = world.IsAlive(pulse.Target) ? world.TryGet<AttributeSet>(pulse.Target) : nullptr;
        if (def != nullptr && set != nullptr)
            ApplyModifiersToBase(world, { pulse.Target, pulse.Def }, *set, *def, pulse.Scale, attributes);
    }
    pulses.clear();
}

bool HasLostItsTargetOrOwner(const World& world, const ActiveEffect& effect)
{
    return !world.IsAlive(effect.Target) || (effect.Owner.IsSet() && !world.IsAlive(effect.Owner.Entity));
}

void TickEffectsImpl(
    World& world,
    const StoragePartitionSet* partitions)
{
    if (!world.IsRegistered<ActiveEffect>())
        return;
    const EffectRegistry* effReg = std::as_const(world).TryGetResource<EffectRegistry>();
    EffectPassState& state = PassStateOf(world);
    const bool hasClocks = world.IsRegistered<ActorTime>();

    Query<Write<ActiveEffect>> query(world);
    query.ForEachChunk([&](auto& view)
    {
        auto effects = view.template Write<ActiveEffect>();
        const EntityIndex* indices = view.Entities();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            ActiveEffect& ae = effects[i];
            const EntityId self = world.ResolveEntityIndex(indices[i]);
            if (HasLostItsTargetOrOwner(world, ae))
            {
                state.Ending.push_back(self);
                continue;
            }
            if (!TargetIsActive(world, ae.Target, partitions))
                continue;

            const EffectDefinition* def = effReg != nullptr ? effReg->Get(ae.Def) : nullptr;
            if (def == nullptr)
            {
                state.Ending.push_back(self);
                continue;
            }
            // A hastened target may cross more than one of its own ticks in one of
            // the simulation's; a slowed one may cross none.
            const ActorTime* clock = ae.TimeDomain == EffectTimeDomain::Target && hasClocks
                ? std::as_const(world).TryGet<ActorTime>(ae.Target)
                : nullptr;
            const std::uint32_t steps = clock != nullptr ? ActorTicksAdvanced(*clock) : 1;
            for (std::uint32_t step = 0; step < steps; ++step)
            {
                if (ae.PeriodTicks > 0 && --ae.TicksToPeriod == 0)
                {
                    state.Pulses.push_back({ ae.Target, ae.Def, ae.Sequence, ae.Scale });
                    ae.TicksToPeriod = ae.PeriodTicks;
                }
                if (ae.RemainingTicks != kEffectNeverEnds && --ae.RemainingTicks == 0)
                {
                    state.Ending.push_back(self);
                    break;
                }
            }
        }
    });

    EndCollected(world, state.Ending);
    ApplyPulses(world, state.Pulses);
}

template <typename Folds>
void FoldActiveEffectsWhere(World& world, Folds folds)
{
    const EffectRegistry* effReg = std::as_const(world).TryGetResource<EffectRegistry>();
    if (effReg == nullptr || !world.IsRegistered<ActiveEffect>())
        return;
    EffectPassState& state = PassStateOf(world);

    state.Fold.clear();
    state.Effects.In(world).ForEachChunk([&](auto& view)
    {
        const auto effects = view.template Read<ActiveEffect>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const ActiveEffect& ae = effects[i];
            if (ae.PeriodTicks > 0 || !world.IsAlive(ae.Target) || !folds(ae.Target))
                continue;
            state.Fold.push_back({ ae.Target, ae.Def, ae.Sequence, ae.Scale });
        }
    });

    // Floating-point folds depend on order, and storage order depends on this
    // World's history, so the fold walks a canonical order instead.
    std::sort(state.Fold.begin(), state.Fold.end(), [](const auto& a, const auto& b) {
        return std::tie(a.Target.Index, a.Target.Generation, a.Def.Value, a.Sequence)
             < std::tie(b.Target.Index, b.Target.Generation, b.Def.Value, b.Sequence);
    });

    for (ModifierOp op : { ModifierOp::Add, ModifierOp::Multiply })
    {
        for (const EffectPassState::FoldEntry& entry : state.Fold)
        {
            const EffectDefinition* def = effReg->Get(entry.Def);
            AttributeSet* set = world.TryGet<AttributeSet>(entry.Target);
            if (def == nullptr || set == nullptr)
                continue;
            for (const EffectModifier& m : def->Modifiers)
            {
                if (m.Op != op)
                    continue;
                if (float* c = set->CurrentPtr(m.Attr))
                    ApplyModifier(*c, op, m.Magnitude * entry.Scale);
            }
        }
    }

    // The fold is sorted by target: overrides reset when the target changes.
    EntityId target;
    state.Overrides.clear();
    for (const EffectPassState::FoldEntry& entry : state.Fold)
    {
        const EffectDefinition* def = effReg->Get(entry.Def);
        AttributeSet* set = world.TryGet<AttributeSet>(entry.Target);
        if (def == nullptr || set == nullptr)
            continue;
        if (entry.Target != target)
        {
            target = entry.Target;
            state.Overrides.clear();
        }
        for (const EffectModifier& m : def->Modifiers)
        {
            float* c = m.Op == ModifierOp::Override ? set->CurrentPtr(m.Attr) : nullptr;
            if (c == nullptr)
                continue;
            const auto held = std::ranges::find(state.Overrides, m.Attr, &EffectPassState::Override::Attribute);
            if (held != state.Overrides.end() && m.Precedence < held->Precedence)
                continue;
            if (held != state.Overrides.end() && m.Precedence == held->Precedence && held->Def != entry.Def)
                RecordOverrideTie(world, { m.Attr, entry.Def, held->Def });
            ApplyModifier(*c, ModifierOp::Override, m.Magnitude * entry.Scale);
            if (held != state.Overrides.end())
                *held = { m.Attr, m.Precedence, entry.Def };
            else
                state.Overrides.push_back({ m.Attr, m.Precedence, entry.Def });
        }
    }
}

void FoldActiveEffectsImpl(
    World& world,
    const StoragePartitionSet* partitions)
{
    FoldActiveEffectsWhere(world, [&](EntityId target) { return TargetIsActive(world, target, partitions); });
}

void ResolveTargets(World& world, std::span<const EntityId> sortedTargets)
{
    const AttributeRegistry* registry = std::as_const(world).TryGetResource<AttributeRegistry>();
    if (registry == nullptr || !world.IsRegistered<AttributeSet>())
        return;
    for (EntityId target : sortedTargets)
        if (AttributeSet* set = world.IsAlive(target) ? world.TryGet<AttributeSet>(target) : nullptr)
            std::copy_n(set->Base, set->Count, set->Current);
    FoldActiveEffectsWhere(world, [&](EntityId target) { return std::ranges::binary_search(sortedTargets, target); });
    for (EntityId target : sortedTargets)
        if (AttributeSet* set = world.IsAlive(target) ? world.TryGet<AttributeSet>(target) : nullptr)
            ClampAttributeSet(*registry, *set);
}

EntityId SpawnLastingEffect(World& world, ActiveEffect ae, const EffectDefinition& definition, const FixedSimTime& now)
{
    const EntityId target = ae.Target;
    const EffectDefinition* def = &definition;
    if (world.TryGet<GameplayTagContainer>(target) != nullptr)
    {
        GameplayTagContainer& tags = *world.TryGet<GameplayTagContainer>(target);
        for (GameplayTagId tag : def->GrantedTags)
            if (tag.IsValid() && ae.GrantedTagCount < kEffectGrantedTagCapacity
                && tags.Grant(tag) != GameplayTagWrite::Full)
                ae.GrantedTags[ae.GrantedTagCount++] = tag;
    }

    const AttributeRegistry* attributes = std::as_const(world).TryGetResource<AttributeRegistry>();
    const AttributeSet* set = std::as_const(world).TryGet<AttributeSet>(target);
    if (attributes != nullptr && set != nullptr && attributes->WatchesThresholds())
        SeedAttributeWatch(world, target, *set, *attributes);
    const EntityId fx = world.CreateEntity(StoragePartitionId::Default());
    world.AddComponent<ActiveEffect>(fx, ae);
    NoteUnresolved(world, target);

    if (def->TimeScale != 1.0f && world.IsRegistered<ActorTimeLeases>() && world.IsRegistered<ActorTime>()
        && world.HasComponent<ActorTime>(target))
    {
        if (!world.HasComponent<ActorTimeLeases>(target))
            world.AddComponent<ActorTimeLeases>(target, ActorTimeLeases{});
        (void)AcquireActorTimeLease(*world.TryGet<ActorTimeLeases>(target), LeaseOwner{ .Entity = fx },
                                    std::llround(static_cast<double>(def->TimeScale) * static_cast<double>(kActorTimeOne)),
                                    now.TickIndex);
    }
    return fx;
}
} // namespace

void NoteCause(EffectPassState& state, const EffectCause& cause)
{
    const auto same = std::ranges::find_if(state.Causes, [&](const EffectCause& noted) {
        return noted.Target == cause.Target && noted.Attribute == cause.Attribute && noted.Lowered == cause.Lowered;
    });
    if (same != state.Causes.end())
        state.Causes.erase(same);
    state.Causes.push_back(cause);
}

EffectPassState& PassStateOf(World& world)
{
    if (EffectPassState* state = world.TryGetResource<EffectPassState>())
        return *state;
    return world.AddResource<EffectPassState>();
}

std::uint64_t RefusedNanAttributeWrites(const World& world)
{
    const EffectPassState* state = world.TryGetResource<EffectPassState>();
    return state != nullptr ? state->NanWritesRefused : 0;
}

void ResolveUnresolvedTargets(World& world, const StoragePartitionSet& partitions)
{
    std::vector<EntityId>& unresolved = PassStateOf(world).Unresolved;
    std::ranges::sort(unresolved);
    const auto [first, last] = std::ranges::unique(unresolved);
    unresolved.erase(first, last);
    std::erase_if(unresolved, [&](EntityId target) {
        return !world.IsAlive(target) || !partitions.Contains(world.GetEntityPartition(target));
    });
    ResolveTargets(world, unresolved);
    PassStateOf(world).Unresolved.clear();
}

EntityId ApplyEffect(World& world, EntityId target, EffectId effect, const FixedSimTime& now,
                     LeaseOwner owner, float scale, const EffectSource& source, EffectKeeping keeping)
{
    const EffectRegistry* effReg =
        std::as_const(world).TryGetResource<EffectRegistry>();
    if (effReg == nullptr || !world.IsAlive(target))
        return {};
    const EffectDefinition* def = effReg->Get(effect);
    if (def == nullptr)
        return {};

    if (def->Duration == EffectDuration::Instant)
    {
        const AttributeRegistry* attrReg =
            std::as_const(world).TryGetResource<AttributeRegistry>();
        if (AttributeSet* set = world.TryGet<AttributeSet>(target))
            ApplyModifiersToBase(world, { target, effect, &source }, *set, *def, scale, attrReg);
        return {};
    }

    const GameplayTagContainer* held = std::as_const(world).TryGet<GameplayTagContainer>(target);
    if (held != nullptr && !AdmitGameplayTags(world, target, *held, def->GrantedTags))
        return {};
    const EffectApplicationAdmission* admission = std::as_const(world).TryGetResource<EffectApplicationAdmission>();
    if (admission != nullptr && admission->Admit != nullptr && !admission->Admit(world, target, effect))
        return {};

    ActiveEffect ae{};
    ae.Target = target;
    ae.Def = effect;
    ae.Owner = owner;
    ae.Scale = scale;
    ae.TimeDomain = def->TimeDomain;
    ae.Sequence = PassStateOf(world).NextSequence++;
    ae.Revision = effReg->Revision(effect);
    ae.Kept = keeping == EffectKeeping::Kept || (keeping == EffectKeeping::ByOwner && !owner.IsSet());
    if (def->Duration == EffectDuration::Duration)
        ae.RemainingTicks = TicksFor(def->DurationSeconds, now.DeltaSeconds);
    if (def->Period > 0.0f)
    {
        ae.PeriodTicks = TicksFor(def->Period, now.DeltaSeconds);
        ae.TicksToPeriod = ae.PeriodTicks;
    }

    const EntityId fx = SpawnLastingEffect(world, ae, *def, now);
    if (admission != nullptr && admission->Applied != nullptr)
        admission->Applied(world, target, effect, fx);
    return fx;
}

EntityId RestoreEffect(World& world, EntityId target, const KeptEffect& kept, const FixedSimTime& now)
{
    const EffectRegistry* effReg = std::as_const(world).TryGetResource<EffectRegistry>();
    const EffectDefinition* def = effReg != nullptr ? effReg->Get(kept.Effect) : nullptr;
    if (def == nullptr || def->Duration == EffectDuration::Instant || !world.IsAlive(target))
        return {};
    const PersistentEntityIndex* index = std::as_const(world).TryGetResource<PersistentEntityIndex>();
    const EntityId owner = kept.Owner.IsValid() && index != nullptr ? index->TryResolve(kept.Owner) : EntityId{};

    ActiveEffect ae{};
    ae.Target = target;
    ae.Def = kept.Effect;
    ae.Owner = world.IsAlive(owner) ? LeaseOwner{ .Entity = owner, .Key = kept.OwnerKey } : LeaseOwner{};
    ae.Scale = kept.Scale;
    ae.TimeDomain = def->TimeDomain;
    ae.Sequence = PassStateOf(world).NextSequence++;
    ae.Revision = effReg->Revision(kept.Effect);
    ae.Kept = true;
    if (def->Duration == EffectDuration::Duration)
        ae.RemainingTicks = kept.RemainingTicks == kEffectNeverEnds ? TicksFor(def->DurationSeconds, now.DeltaSeconds)
                                                                    : std::max<std::uint32_t>(kept.RemainingTicks, 1);
    if (def->Period > 0.0f)
    {
        ae.PeriodTicks = TicksFor(def->Period, now.DeltaSeconds);
        ae.TicksToPeriod = std::clamp<std::uint32_t>(kept.TicksToPeriod, 1, ae.PeriodTicks);
    }
    return SpawnLastingEffect(world, ae, *def, now);
}

bool RemoveEffect(World& world, EntityId effect)
{
    if (!world.IsAlive(effect) || !world.HasComponent<ActiveEffect>(effect))
        return false;
    EndEffect(world, effect);
    return true;
}

std::size_t RemoveEffectsOwnedBy(World& world, const LeaseOwner& owner)
{
    if (!owner.IsSet() || !world.IsRegistered<ActiveEffect>())
        return 0;
    EffectPassState& state = PassStateOf(world);
    FindEffectsOwnedBy(world, owner, state.Ending);
    const std::size_t ended = state.Ending.size();
    EndCollected(world, state.Ending);
    return ended;
}

namespace
{
template <typename Matches>
std::size_t RemoveEffectsOnWhere(World& world, EntityId target, Matches matches)
{
    if (!target.IsValid() || !world.IsRegistered<ActiveEffect>())
        return 0;
    EffectPassState& state = PassStateOf(world);
    Query<Read<ActiveEffect>> query(world);
    query.ForEachChunk([&](auto& view)
    {
        const auto effects = view.template Read<ActiveEffect>();
        const EntityIndex* indices = view.Entities();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            if (effects[i].Target == target && matches(effects[i]))
                state.Ending.push_back(world.ResolveEntityIndex(indices[i]));
    });
    const std::size_t ended = state.Ending.size();
    EndCollected(world, state.Ending);
    return ended;
}
}

std::size_t RemoveEffectsOn(World& world, EntityId target, EffectId effect)
{
    return RemoveEffectsOnWhere(world, target, [effect](const ActiveEffect& active) { return active.Def == effect; });
}

std::size_t RemoveEffectsOn(World& world, EntityId target, const GameplayTagQuery& kinds)
{
    const EffectRegistry* effects = std::as_const(world).TryGetResource<EffectRegistry>();
    const GameplayTagRegistry* tags = std::as_const(world).TryGetResource<GameplayTagRegistry>();
    if (effects == nullptr || tags == nullptr)
        return 0;
    return RemoveEffectsOnWhere(world, target, [&](const ActiveEffect& active) {
        const EffectDefinition* definition = effects->Get(active.Def);
        return definition != nullptr && kinds.Matches(definition->Kinds, *tags);
    });
}

void FindEffectsOwnedBy(const World& world, const LeaseOwner& owner, std::vector<EntityId>& out)
{
    if (!owner.IsSet() || !world.IsRegistered<ActiveEffect>())
        return;
    Query<Read<ActiveEffect>> query(world);
    query.ForEachChunk([&](auto& view)
    {
        const auto effects = view.template Read<ActiveEffect>();
        const EntityIndex* indices = view.Entities();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            if (effects[i].Owner == owner)
                out.push_back(world.ResolveEntityIndex(indices[i]));
    });
}

bool IsEffectInstanceCurrent(const World& world, EntityId instance)
{
    const ActiveEffect* active = world.IsAlive(instance) ? world.TryGet<ActiveEffect>(instance) : nullptr;
    const EffectRegistry* effects = world.TryGetResource<EffectRegistry>();
    return active != nullptr && effects != nullptr && active->Revision == effects->Revision(active->Def);
}

void TickEffects(World& world)
{
    TickEffectsImpl(world, nullptr);
}

void TickEffects(
    World& world,
    const StoragePartitionSet& partitions)
{
    TickEffectsImpl(world, &partitions);
}

void FoldActiveEffects(World& world)
{
    FoldActiveEffectsImpl(world, nullptr);
}

void FoldActiveEffects(
    World& world,
    const StoragePartitionSet& partitions)
{
    FoldActiveEffectsImpl(world, &partitions);
}

void ResolveAttributesWithEffects(World& world)
{
    ResetAttributesToBase(world);
    FoldActiveEffects(world);
    ClampAttributes(world);
    PassStateOf(world).Unresolved.clear();
}

void ResolveAttributesWithEffects(
    World& world,
    const StoragePartitionSet& partitions)
{
    ResetAttributesToBase(world, partitions);
    FoldActiveEffects(world, partitions);
    ClampAttributes(world, partitions);
    PassStateOf(world).Unresolved.clear();
}
