#include <abilities/AbilitySystem.h>

#include <abilities/AbilityPredictionJournal.h>
#include <world/SimulationTimeline.h>

#include "AbilityPass.h"

#include <abilities/AbilityEffectGrants.h>
#include <abilities/AbilityGrantEntries.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityRequestQueue.h>
#include <abilities/AbilityRequestRefusals.h>
#include <app/GameContexts.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/Query.h>
#include <ecs/StoragePartitionSet.h>
#include <effects/ActiveEffect.h>
#include <gameplay_tags/GameplayTagOverflow.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <input/InputActionSource.h>
#include <input/InputActionVocabulary.h>
#include <world/SimulationAuthority.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace
{
    struct AbilityPressCandidate
    {
        AbilityGrant Grant;
        std::int32_t Priority = 0;
        AbilityConsume Consume = AbilityConsume::Exclusive;
        AbilityWhenBlocked WhenBlocked = AbilityWhenBlocked::Consume;
    };

    struct AbilityPressScratch
    {
        std::vector<AbilityPressCandidate> Candidates;
        std::vector<std::size_t> Order;
    };

    // Buffers a pass reuses, so a warm pass allocates nothing for them.
    struct AbilityPassScratch
    {
        explicit AbilityPassScratch(const World& world)
            : Granted(world)
        {
        }

        struct EffectGrant
        {
            EntityId Target;
            EntityId Effect;
            std::uint16_t Entry = kAbilityNoGrantEntry;
            EntityId Source;
        };

        Query<Read<AbilityGrants>> Granted;
        std::optional<Query<Read<ActiveEffect>>> Effects;
        std::vector<EffectGrant> EffectGrants;
        std::vector<EffectGrant> Refused;
        std::vector<EffectGrant> StillRefused;
        std::vector<EntityId> Actors;
        std::vector<AbilityRequest> Requests;
        AbilityPressScratch Press;
        std::unordered_map<EntityId, std::uint8_t, EntityIdHash> RequestsByActor;
        std::vector<std::string> Problems;
        AbilityPassBuffers Buffers;
    };

    const AbilityEffectiveBinding* RecordBinding(const AbilityGrantEntries& entries, const AbilityActor& actor,
                                                 const AbilityRecord& record)
    {
        const AbilityGrant* grant = actor.Grant(record.Grant);
        return grant != nullptr ? entries.Binding(grant->Entry) : nullptr;
    }

    // A press: a toggle it ends, else the bindings it starts (docs/gameplay/abilitykit.md,
    // "Grants and input").
    void Press(AbilityPass& pass, const AbilityActor& actor, const AbilityGrantEntries& entries,
               const GameplayTagRegistry* tags, AbilityPressScratch& scratch, std::uint8_t action, std::uint8_t edge)
    {
        std::vector<AbilityPressCandidate>& candidates = scratch.Candidates;
        std::vector<std::size_t>& order = scratch.Order;
        bool toggled = false;
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
        {
            AbilityRecord& record = actor.Record(slot);
            const AbilityEffectiveBinding* binding = RecordBinding(entries, actor, record);
            if (!pass.Runs(actor, slot) || record.TriggerAction != action || binding == nullptr
                || binding->Policy != AbilityInputPolicy::Toggle)
                continue;
            record.Released = true;
            pass.Run(actor, slot);
            toggled = true;
        }
        if (toggled)
            return;

        const std::span<const AbilityGrant> grants = actor.Grants();
        static const GameplayTagContainer kNoTags{};
        const GameplayTagContainer* held = actor.Tags();

        // Copies: a start may revoke or add grants, or intern a grant entry, moving the
        // grants and the bindings they came from.
        candidates.clear();
        for (const AbilityGrant& grant : grants)
        {
            const AbilityEffectiveBinding* bound = entries.Binding(grant.Entry);
            if (bound == nullptr || bound->Action != action)
                continue;
            if (bound->HasContext
                && (tags == nullptr || !bound->Context.Matches(held != nullptr ? *held : kNoTags, *tags)))
                continue;
            candidates.push_back({ .Grant = grant, .Priority = bound->Priority, .Consume = bound->Consume,
                                   .WhenBlocked = bound->WhenBlocked });
        }
        const std::size_t count = candidates.size();
        // Priority alone orders them; equal priorities keep grant order.
        order.resize(count);
        for (std::size_t i = 0; i < count; ++i)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t a, std::size_t b) { return candidates[a].Priority > candidates[b].Priority; });

        const auto keyOf = [&](std::size_t i) {
            return AbilityActivationKey{ .CommandTick = pass.Tick(), .Ability = candidates[i].Grant.Ability, .Origin = edge };
        };
        for (std::size_t at = 0; at < count;)
        {
            const std::size_t i = order[at];
            const std::int32_t priority = candidates[i].Priority;
            std::size_t exclusives = 0;
            std::size_t next = at;
            for (; next < count && candidates[order[next]].Priority == priority; ++next)
                exclusives += candidates[order[next]].Consume == AbilityConsume::Exclusive ? 1 : 0;
            if (exclusives > 1)
            {
                pass.Trace({ .Actor = actor.Entity, .Key = keyOf(i), .Event = AbilityTraceEvent::BindingAmbiguous });
                break;
            }
            const std::size_t* exclusive = std::find_if(order.data() + at, order.data() + next, [&](std::size_t c) {
                return candidates[c].Consume == AbilityConsume::Exclusive;
            });
            if (exclusive == order.data() + next)
            {
                at = next;
                continue;
            }
            if (pass.TryStart(actor, candidates[*exclusive].Grant, keyOf(*exclusive), action, EntityId{}).Started())
                break;
            if (candidates[*exclusive].WhenBlocked == AbilityWhenBlocked::Consume)
            {
                pass.Trace({ .Actor = actor.Entity, .Key = keyOf(*exclusive), .Event = AbilityTraceEvent::Blocked });
                break;
            }
            at = next;
        }
        for (std::size_t i = 0; i < count; ++i)
            if (candidates[i].Consume == AbilityConsume::Observe)
                (void)pass.TryStart(actor, candidates[i].Grant, keyOf(i), action, EntityId{});
    }

    // A release, genuine or not, reaches only the activations its action started.
    void Release(AbilityPass& pass, const AbilityActor& actor, const AbilityGrantEntries& entries, std::uint8_t action,
                 bool interrupted)
    {
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
        {
            AbilityRecord& record = actor.Record(slot);
            if (!pass.Runs(actor, slot) || record.TriggerAction != action)
                continue;
            const AbilityEffectiveBinding* binding = RecordBinding(entries, actor, record);
            if (binding == nullptr || binding->Policy == AbilityInputPolicy::Press)
                continue;
            if (interrupted && binding->OnInterrupt == AbilityInterrupt::Cancel)
            {
                pass.End(actor, slot, AbilityEndReason::InputInterrupted);
                continue;
            }
            // A toggle ends on its next press; its release is the key coming up.
            if (binding->Policy == AbilityInputPolicy::Toggle && !interrupted)
                continue;
            record.Released = true;
            pass.Run(actor, slot);
        }
    }

    const AbilityGrant* RequestedGrant(const World& world, const AbilityActor& actor, const AbilityRequest& request)
    {
        const AbilityGrantEntries* entries = world.TryGetResource<AbilityGrantEntries>();
        if (entries == nullptr)
            return nullptr;
        const AbilityGrant* found = nullptr;
        std::int32_t foundPriority = 0;
        for (const AbilityGrant& grant : actor.Grants())
        {
            if (grant.Ability != request.Ability || (request.Source.IsValid() && ResolvePersistableRef(world, grant.Source) != request.Source))
                continue;
            const AbilityEffectiveBinding* binding = entries->Binding(grant.Entry);
            const std::int32_t priority = binding != nullptr ? binding->Priority : 0;
            if (found == nullptr || priority > foundPriority
                || (priority == foundPriority && grant.Id.Value < found->Id.Value))
            {
                found = &grant;
                foundPriority = priority;
            }
        }
        return found;
    }

    AbilityRefusal StartTransient(AbilityPass& pass, World& world, const AbilityActor& actor,
                                  const AbilityRequest& request, const AbilityActivationKey& key)
    {
        const AbilityGrantEntries* entries = world.TryGetResource<AbilityGrantEntries>();
        const AbilityGrantEntry* entry = entries != nullptr ? entries->Find(request.Entry) : nullptr;
        if (entry == nullptr || (request.Source.IsValid() && !world.IsAlive(request.Source)))
            return pass.Refuse(request.Actor, key, AbilityRefusal::NotGranted).Refusal;
        const AbilityGrantId id = AbilityGrantRoom(world, request.Actor) > 0
            ? GrantAbility(world, request.Actor, entry->Ability, AbilityGrantKind::Transient, request.Entry, {},
                           PersistableRef{ .Entity = request.Source, .Target = {} })
            : AbilityGrantId{};
        if (!id.IsValid())
            return pass.Refuse(request.Actor, key, AbilityRefusal::Capacity).Refusal;
        const AbilityGrant grant = *actor.Grant(id);
        const AbilityStart start = pass.TryStart(actor, grant, key, kAbilityNoTrigger, request.Instigator);
        if (!start.Started())
            (void)RevokeAbilityGrant(world, request.Actor, id);
        return start.Refusal;
    }

    AbilityRefusal StartGranted(AbilityPass& pass, const World& world, const AbilityActor& actor,
                                const AbilityRequest& request, const AbilityActivationKey& key)
    {
        const AbilityGrant* found = RequestedGrant(world, actor, request);
        if (found == nullptr)
            return pass.Refuse(request.Actor, key, AbilityRefusal::NotGranted).Refusal;
        const AbilityGrant grant = *found;
        return pass.TryStart(actor, grant, key, kAbilityNoTrigger, request.Instigator).Refusal;
    }

    void CancelRequested(AbilityPass& pass, const AbilityActor& actor, AbilityId ability)
    {
        for (std::size_t slot = 0; slot < kAbilitySlotCapacity; ++slot)
            if (pass.Runs(actor, slot) && actor.Record(slot).Key.Ability == ability)
                pass.End(actor, slot, AbilityEndReason::ExplicitCancel);
    }

    // The ability a request starts: its entry's, for one that names an entry.
    AbilityId AbilityAskedFor(const World& world, const AbilityRequest& request)
    {
        const AbilityGrantEntries* entries = world.TryGetResource<AbilityGrantEntries>();
        const AbilityGrantEntry* entry = request.Kind == AbilityRequestKind::ActivateEntry && entries != nullptr
            ? entries->Find(request.Entry)
            : nullptr;
        return entry != nullptr ? entry->Ability : request.Ability;
    }

    AbilityRefusal AnswerRequest(AbilityPass& pass, World& world, const StoragePartitionSet* partitions,
                                 AbilityRequestQueue& queue, const AbilityRequest& request,
                                 const AbilityActivationKey& key)
    {
        if (!world.IsAlive(request.Actor))
            return AbilityRefusal::None;
        // A dormant actor keeps its request for the tick it wakes.
        if (partitions != nullptr && !partitions->Contains(world.GetEntityPartition(request.Actor)))
        {
            if (queue.Pending.size() >= kAbilityDormantRequestCapacity)
                return pass.Refuse(request.Actor, key, AbilityRefusal::Capacity).Refusal;
            queue.Push(request);
            return AbilityRefusal::None;
        }
        if (!world.HasComponent<ActiveAbilities>(request.Actor))
            return request.Kind == AbilityRequestKind::Cancel
                ? AbilityRefusal::None
                : pass.Refuse(request.Actor, key, AbilityRefusal::NotGranted).Refusal;
        const AbilityActor actor{ &world, request.Actor, {}, kLocalInputActionSource,
                                  &world.GetResource<AbilityActivations>(), &world.GetResource<AbilityGrantLists>() };
        switch (request.Kind)
        {
        case AbilityRequestKind::Cancel: CancelRequested(pass, actor, request.Ability); return AbilityRefusal::None;
        case AbilityRequestKind::ActivateEntry: return StartTransient(pass, world, actor, request, key);
        case AbilityRequestKind::Activate: return StartGranted(pass, world, actor, request, key);
        }
        return AbilityRefusal::None;
    }

    void AnswerRequests(AbilityPass& pass, World& world, const StoragePartitionSet* partitions,
                        AbilityPassScratch& scratch)
    {
        AbilityRequestRefusals* refusals = world.TryGetResource<AbilityRequestRefusals>();
        if (refusals != nullptr)
            refusals->LastPass.clear();
        AbilityRequestQueue* queue = world.TryGetResource<AbilityRequestQueue>();
        if (queue == nullptr || queue->Pending.empty())
            return;
        scratch.Requests.swap(queue->Pending);
        queue->Pending.clear();
        scratch.RequestsByActor.clear();
        for (std::size_t i = 0; i < scratch.Requests.size(); ++i)
        {
            const AbilityRequest& request = scratch.Requests[i];
            // Counted per actor so a start's name owes nothing to what others asked.
            std::uint8_t& asked = scratch.RequestsByActor[request.Actor];
            const AbilityActivationKey key{ .CommandTick = pass.Tick(), .Ability = AbilityAskedFor(world, request),
                                            .Origin = static_cast<std::uint8_t>(kAbilityRequestOrigin + asked) };
            asked = std::min<std::uint8_t>(asked + 1, 0x7F);
            const AbilityRefusal refusal = AnswerRequest(pass, world, partitions, *queue, request, key);
            if (refusal != AbilityRefusal::None && refusals != nullptr && request.Kind != AbilityRequestKind::Cancel)
                refusals->LastPass.push_back({ .Actor = request.Actor, .Ability = key.Ability, .Reason = refusal });
        }
        scratch.Requests.clear();
    }

    std::span<const AbilityGrant> GrantsHeld(const World& world, const AbilityGrantLists& lists, EntityId actor)
    {
        const AbilityGrants* grants = world.TryGet<AbilityGrants>(actor);
        return grants != nullptr ? lists.Read(grants->Entries) : std::span<const AbilityGrant>{};
    }

    void RevokeEndedEffectGrants(World& world, const AbilityGrantLists& lists, const AbilityEffectGrants* table,
                                 EntityId actor)
    {
        std::span<const AbilityGrant> grants = GrantsHeld(world, lists, actor);
        for (std::size_t i = grants.size(); i-- > 0;)
        {
            const AbilityGrant grant = grants[i];
            if (grant.Kind != AbilityGrantKind::Effect)
                continue;
            const ActiveEffect* effect = world.IsAlive(grant.Holder) ? world.TryGet<ActiveEffect>(grant.Holder) : nullptr;
            const std::span<const std::uint16_t> granting =
                effect != nullptr && table != nullptr ? table->Of(grant.Holder, effect->Def) : std::span<const std::uint16_t>{};
            if (std::ranges::find(granting, grant.Entry) != granting.end())
                continue;
            (void)RevokeAbilityGrant(world, actor, grant.Id);
            grants = GrantsHeld(world, lists, actor);
        }
    }

    void TraceGrantRefused(World& world, const AbilityPassScratch::EffectGrant& refused, AbilityId ability,
                           const FixedSimTime& now)
    {
        if (AbilityTrace* trace = world.TryGetResource<AbilityTrace>())
            trace->Record({ .Tick = now.TickIndex,
                            .Actor = refused.Target,
                            .Key = { .CommandTick = now.TickIndex, .Ability = ability },
                            .Event = AbilityTraceEvent::GrantRefused,
                            .Refusal = ability.IsValid() ? AbilityRefusal::Capacity : AbilityRefusal::Undefined });
    }

    // An actor holds an effect's grants while the effect lasts: granted the pass after
    // it applies, revoked the pass after it ends, so both machines agree on the tick.
    void SyncEffectGrants(World& world, const AbilityGrantLists& lists, const StoragePartitionSet* partitions,
                          AbilityPassScratch& scratch, const FixedSimTime& now)
    {
        scratch.Actors.clear();
        scratch.Granted.ForEachChunk([&](auto& view) {
            if (partitions != nullptr && !partitions->Contains(view.Partition()))
                return;
            const auto rows = view.template Read<AbilityGrants>();
            const EntityIndex* indices = view.Entities();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
                if (rows[i].EffectHeld > 0)
                    scratch.Actors.push_back(world.ResolveEntityIndex(indices[i]));
        });
        AbilityEffectGrants* table = world.TryGetResource<AbilityEffectGrants>();
        for (const EntityId actor : scratch.Actors)
            RevokeEndedEffectGrants(world, lists, table, actor);
        if (table != nullptr)
            table->ForgetEnded(world);

        const AbilityGrantEntries* entries = world.TryGetResource<AbilityGrantEntries>();
        if (table == nullptr || table->Empty() || entries == nullptr || !world.IsRegistered<ActiveEffect>())
            return;
        if (!scratch.Effects)
            scratch.Effects.emplace(world);
        scratch.EffectGrants.clear();
        scratch.Effects->ForEachChunk([&](auto& view) {
            const auto effects = view.template Read<ActiveEffect>();
            const EntityIndex* indices = view.Entities();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
            {
                const EntityId instance = world.ResolveEntityIndex(indices[i]);
                for (const std::uint16_t entry : table->Of(instance, effects[i].Def))
                    scratch.EffectGrants.push_back({ effects[i].Target, instance, entry, effects[i].Owner.Entity });
            }
        });
        scratch.StillRefused.clear();
        for (const AbilityPassScratch::EffectGrant& pending : scratch.EffectGrants)
        {
            if (!world.IsAlive(pending.Target)
                || (partitions != nullptr && !partitions->Contains(world.GetEntityPartition(pending.Target))))
                continue;
            if (!world.HasComponent<AbilityGrants>(pending.Target))
                world.AddComponent<AbilityGrants>(pending.Target, AbilityGrants{});
            const bool held = std::ranges::any_of(GrantsHeld(world, lists, pending.Target), [&](const AbilityGrant& grant) {
                return grant.Kind == AbilityGrantKind::Effect && grant.Holder == pending.Effect
                    && grant.Entry == pending.Entry;
            });
            if (held)
                continue;
            const AbilityId ability = entries->Find(pending.Entry)->Ability;
            if (GrantAbility(world, pending.Target, ability, AbilityGrantKind::Effect, pending.Entry, pending.Effect,
                             PersistableRef{ .Entity = pending.Source, .Target = {} })
                    .IsValid())
                continue;
            scratch.StillRefused.push_back(pending);
            const bool known = std::ranges::any_of(scratch.Refused, [&](const AbilityPassScratch::EffectGrant& refused) {
                return refused.Effect == pending.Effect && refused.Entry == pending.Entry;
            });
            if (!known)
                TraceGrantRefused(world, pending, ability, now);
        }
        std::swap(scratch.Refused, scratch.StillRefused);
        if (AbilityGrantReservations* reservations = world.TryGetResource<AbilityGrantReservations>())
            reservations->Release(world);
    }

    void RefreshBindings(World& world, AbilityGrantEntries& entries, std::vector<std::string>& problems)
    {
        const AbilityRegistry* abilities = world.TryGetResource<AbilityRegistry>();
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        if (abilities == nullptr || tags == nullptr)
            return;
        const InputActionVocabulary* vocabulary = world.TryGetResource<InputActionVocabulary>();
        problems.clear();
        entries.Refresh(*abilities, vocabulary != nullptr ? vocabulary->Actions : nullptr,
                        vocabulary != nullptr ? vocabulary->Revision : 0, *tags, problems);
    }
}

void RunAbilityPass(World& world, const AbilityHost& host, const FixedSimTime& now,
                    const StoragePartitionSet* partitions, const AbilitySettings& settings)
{
    if (!world.IsRegistered<AbilityGrants>())
        return;
    if (AbilityActivations* activations = world.TryGetResource<AbilityActivations>())
        activations->CollectOrphans(world);
    AbilityGrantLists& grantLists = world.HasResource<AbilityGrantLists>() ? world.GetResource<AbilityGrantLists>()
                                                                           : world.AddResource<AbilityGrantLists>();
    grantLists.DropUnreferenced();
    // A client runs only its guesses at its own pawn, on that pawn's command timeline.
    const bool authority = IsSimulationAuthority(world);
    const PredictedSimulation* predicted = authority ? nullptr : world.TryGetResource<PredictedSimulation>();
    if (!authority && (predicted == nullptr || !world.IsAlive(predicted->Entity)))
        return;
    AbilityGrantEntries* entries = world.TryGetResource<AbilityGrantEntries>();
    if (entries == nullptr)
        return;
    AbilityPassScratch& scratch = world.HasResource<AbilityPassScratch>() ? world.GetResource<AbilityPassScratch>()
                                                                          : world.AddResource<AbilityPassScratch>(world);
    RefreshBindings(world, *entries, scratch.Problems);
    if (host.Logging != nullptr)
        for (const std::string& problem : scratch.Problems)
            host.Logging->GetLogger<AbilitySystem>().Warn("{}", problem);
    if (authority)
        SyncEffectGrants(world, grantLists, partitions, scratch, now);

    // Operations create and destroy entities, so the actors are gathered first and
    // nothing runs inside the query.
    scratch.Actors.clear();
    if (authority)
        scratch.Granted.ForEachChunk([&](auto& view) {
            if (partitions != nullptr && !partitions->Contains(view.Partition()))
                return;
            const EntityIndex* indices = view.Entities();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
                scratch.Actors.push_back(world.ResolveEntityIndex(indices[i]));
        });
    else if (world.HasComponent<AbilityGrants>(predicted->Entity))
    {
        // Only the one actor this client predicts ever makes a guessed cue.
        if (!world.HasComponent<AbilityPredictedCues>(predicted->Entity))
            world.AddComponent<AbilityPredictedCues>(predicted->Entity);
        scratch.Actors.push_back(predicted->Entity);
    }

    FixedSimTime tick = now;
    if (!authority)
        tick.TickIndex = SimulationTickOf(world, predicted->Entity, now.TickIndex);
    AbilityPass pass(world, scratch.Buffers, host, tick, settings.StepBudget, settings.LingerTicks, !authority);
    const InputActionSources sources(world);
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const auto actorOf = [&](EntityId entity) {
        const InputActionSourceRef* ref =
            world.IsRegistered<InputActionSourceRef>() ? world.TryGet<InputActionSourceRef>(entity) : nullptr;
        return AbilityActor{ &world, entity, sources.TickFor(entity),
                             ref != nullptr ? ref->Source : kLocalInputActionSource, &world.GetResource<AbilityActivations>(),
                             &grantLists };
    };
    const auto ready = [&](EntityId entity) {
        return world.IsAlive(entity) && world.HasComponent<ActiveAbilities>(entity);
    };

    for (const EntityId entity : scratch.Actors)
    {
        if (!ready(entity))
            continue;
        pass.Sweep(actorOf(entity));
    }

    for (const EntityId entity : scratch.Actors)
    {
        if (!ready(entity))
            continue;
        const AbilityActor actor = actorOf(entity);
        const std::span<const InputActionEdge> edges = actor.Input.Edges;
        for (std::size_t e = 0; e < edges.size() && actor.Alive(); ++e)
        {
            const InputActionEdge edge = edges[e];
            if (edge.Kind == InputEdgeKind::Press)
                Press(pass, actor, *entries, tags, scratch.Press, edge.Action, static_cast<std::uint8_t>(e));
            else
                Release(pass, actor, *entries, edge.Action, edge.Kind == InputEdgeKind::InterruptedRelease);
        }
    }

    if (authority)
        AnswerRequests(pass, world, partitions, scratch);

    for (const EntityId entity : scratch.Actors)
        if (ready(entity))
            pass.Advance(actorOf(entity));
    for (const EntityId entity : scratch.Actors)
        if (ready(entity))
            pass.Linger(actorOf(entity));

    if (AbilityPredictionJournal* journal = authority ? nullptr : world.TryGetResource<AbilityPredictionJournal>())
        for (const EntityId entity : scratch.Actors)
            journal->Note(world, entity);
}

AbilitySystem::AbilitySystem(AbilityHost host)
    : Host(host)
    , TagOverflowLog(host.Logging != nullptr ? &host.Logging->GetLogger<GameplayTagOverflow>() : nullptr)
{
    if (Host.Console == nullptr)
        return;
    const auto setting = [&](const char* name, std::uint32_t& value, double minimum, const char* help) {
        (void)Host.Console->RegisterCVar({
            .Name = name,
            .Owner = "engine",
            .Type = CVarType::Int,
            .DefaultValue = static_cast<std::int64_t>(value),
            .CurrentValue = static_cast<std::int64_t>(value),
            .Flags = CVarFlags::None,
            .Help = help,
            .Source = { "engine" },
            .Min = minimum,
            .Max = 1024.0,
            .OnChange = [&value](const CVarChangeContext& ctx) {
                value = static_cast<std::uint32_t>(std::get<std::int64_t>(ctx.NewValue));
            },
        });
    };
    setting("ability.step_budget", Values.StepBudget, 1.0,
            "Phase transitions one activation may take in one tick; past it the activation ends StepBudget.");
    setting("ability.present_linger_ticks", Values.LingerTicks, 0.0,
            "Ticks an ended activation stays visible for presentation before its slot is freed.");
}

void AbilitySystem::FixedLogic(FixedLogicContext& ctx)
{
    RunAbilityPass(ctx.Entities, Host, ctx.Time, &ctx.Partitions, Values);
    if (TagOverflowLog != nullptr)
        ReportGameplayTagOverflow(ctx.Entities, *TagOverflowLog);
}
