#include <logic/decision/DecisionAgentSystem.h>

#include "DecisionBindings.h"
#include "DecisionRecord.h"
#include "DecisionSlots.h"
#include "VisitedPlaces.h"

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityRequestQueue.h>
#include <abilities/AbilityRequestRefusals.h>
#include <app/GameContexts.h>
#include <ecs/CachedQuery.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/Claims.h>
#include <navigation/NavAgent.h>
#include <navigation/NavTraversal.h>
#include <navigation/ZoneNavigation.h>
#include <perception/ObservationSharing.h>
#include <perception/PerceptionVocabulary.h>
#include <spatial/candidates/CandidateEvaluator.h>
#include <spatial/candidates/CandidateScratch.h>
#include <world/FocusPartitions.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <zone/CrossesZones.h>
#include <zone/ZonePlacement.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>

namespace
{
    // Consecutive entities' multiples of this, less their whole part, fill a period evenly however many there are.
    constexpr double kStaggerStep = 0.6180339887498949;
    // Within this of a step on the ground plane, the step counts as reached.
    constexpr float kArrivedMetres = 1.0f;
    // Within this of a visited place on the ground plane, it counts as reached.
    constexpr float kVisitedMetres = 2.5f;
    // The holder key an agent's one claim is held under.
    constexpr std::uint64_t kClaimKey = 1;

    struct DecidingAgent
    {
        EntityId Entity;
        DecisionAgent* Agent;
        const ObservationMemory* Memory;
        Vec3d Position;
    };

    // An agent the pass saw: whether it may decide this tick, and whether its clock says to.
    struct LiveAgent
    {
        DecidingAgent Agent;
        bool MayDecide = false;
        bool Ready = false;
    };

    // An agent waiting for a place run for the option it chose, and the target it chose it for.
    struct PlaceWaiter
    {
        EntityId Entity;
        std::uint32_t Option = 0;
        EntityId Target;
        Vec3d TargetAt = Vec3d::Zero();
    };

    [[nodiscard]] std::uint64_t Bit(std::uint32_t option) { return option < 64 ? std::uint64_t{ 1 } << option : 0; }

    [[nodiscard]] float FlatDistance(const Vec3d& a, const Vec3d& b)
    {
        Vec3d between = a - b;
        between.Y = 0.0f;
        return between.Magnitude();
    }

    void Request(World& world, AbilityRequestKind kind, EntityId actor, AbilityId ability)
    {
        if (AbilityRequestQueue* queue = world.TryGetResource<AbilityRequestQueue>())
            queue->Push({ .Kind = kind, .Actor = actor, .Ability = ability, .Instigator = actor });
    }

    // What memory says of the target, kept for when memory lets go.
    void UpdateContact(DecisionAgent& agent, const ObservationMemoryEntry& target, const World& world, EntityId self)
    {
        agent.Engaged = true;
        agent.ContactPosition = target.Position;
        agent.ContactVelocity = target.Velocity;
        agent.ContactFacing = target.Facing;
        agent.SecondsSinceContact = target.Age;
        if (Sees(world, self, target.Subject))
            agent.SecondsSinceSeen = 0.0f;
    }

    void Tick(DecisionAgent& agent, float elapsed)
    {
        agent.OptionSeconds += elapsed;
        agent.DestinationSeconds += elapsed;
        agent.SecondsSinceContact += elapsed;
        agent.SecondsSinceSeen += elapsed;
        if (agent.Unavailable != 0 && (agent.UnavailableSeconds -= elapsed) <= 0.0f)
            agent.Unavailable = 0;
        agent.UntilDecision -= elapsed;
    }

    // The part of a period an agent's first decision waits.
    float Stagger(EntityId entity)
    {
        const double along = entity.Index * kStaggerStep;
        return static_cast<float>(along - std::floor(along));
    }

    // A whole number of periods on, so an agent that ran late keeps its place in the stagger.
    float NextDecisionIn(float until, float period)
    {
        until += period;
        if (until > 0.0f || period <= 0.0f)
            return std::max(until, 0.0f);
        return until + (std::floor(-until / period) + 1.0f) * period;
    }

    std::uint64_t SelectionSeed(EntityId self, const DecisionAgent& agent)
    {
        return (static_cast<std::uint64_t>(self.Index) << 32) ^ (agent.Decisions * 0x9E3779B97F4A7C15ull);
    }

    bool TargetMovedPast(const DecisionOptionPlan& plan, const ObservationMemoryEntry* target, const Vec3d& chosenFor)
    {
        return target != nullptr && (target->Position - chosenFor).Magnitude() > plan.RepositionDistance;
    }

    // A chosen place stops being worth anything once the target has moved far
    // from where it was when the place was chosen, once it is old, or, for a
    // step, once the agent stands on it.
    bool PlaceStale(const BoundDecisionProfile& runtime, const DecisionAgent& agent, const ObservationMemoryEntry* target,
                    const Vec3d& position)
    {
        const DecisionOptionPlan* plan = agent.HasDestination ? runtime.PlanOf(agent.PlaceOption) : nullptr;
        return plan == nullptr || agent.DestinationSeconds > plan->PositionSeconds
            || (plan->ReplaceOnArrival && FlatDistance(agent.Destination, position) <= kArrivedMetres)
            || TargetMovedPast(*plan, target, agent.DestinationTarget);
    }
}

struct DecisionAgents::State
{
    State(Services services, DecisionHooks hooks)
        : Use(std::move(services))
        , Hooks(std::move(hooks))
        , Slots(Use.Physics)
        , Bindings(Use, Hooks, Slots, Places)
    {
        Slots.Register("visited", [this](const DecisionSlotQuery&) { return Visited.Recent(Group, Now); });
    }

    Services Use;
    DecisionHooks Hooks;
    DecisionSlots Slots;
    VisitedPlaces Visited;
    // Sized for the largest place run content asks for: a search floods far.
    CandidateScratch Places{ CandidateLimits{ .MaxCandidates = 256, .MaxCriteria = 16, .MaxReachableRegions = 4096 } };
    CandidateResultBuffer Results{ 4 };
    DecisionBindings Bindings;
    std::array<GameplayTagId, kNavMaxTraversalKinds> Capabilities{};
    bool Drawing = false;
    CachedQuery<Query<Write<DecisionAgent>, Read<ObservationMemory>, Read<WorldTransform>>> Agents;
    std::vector<DecisionRecord> Records;
    SelectionScratch Selection;
    std::vector<float> InputValues;
    std::vector<EntityId> EntityValues;
    std::vector<LiveAgent> LiveAgents;
    // Oldest first: the order place runs go to agents that found the budget spent.
    std::vector<PlaceWaiter> Waiters;
    GameplayTagId Group;
    double Now = 0.0;
    std::uint32_t WeighedThisTick = 0;
    bool WasDrawing = false;
    // Each group's members, walked once a pass.
    GroupRoster Roster;
    DecisionRunStats Spent;

    DecisionRecord& RecordFor(EntityId agent)
    {
        for (DecisionRecord& record : Records)
            if (record.Agent == agent)
                return record;
        Records.push_back({ .Agent = agent });
        return Records.back();
    }

    [[nodiscard]] const DecisionProfile* ProfileOf(const World& world, EntityId agent) const
    {
        return Hooks.ProfileOf ? Hooks.ProfileOf(world, agent) : nullptr;
    }

    // Its own zone; for an agent that may cross zones, the zone that holds what
    // it places itself about, so its places lie where that is.
    std::optional<ZoneId> PlaceZone(const World& world, EntityId self, const std::optional<Vec3d>& about) const
    {
        const std::optional<ZoneId> own = Use.Runtime != nullptr ? Use.Runtime->ZoneOf(self) : std::nullopt;
        if (!own || !about || !MayCrossZones(world, self))
            return own;
        const std::optional<StoragePartitionId> holding = ZonePartitionOf(world, EntityId{}, *about);
        const RuntimeZoneRecord* record = holding ? Use.Runtime->FindPartition(*holding) : nullptr;
        return record != nullptr ? record->Id : *own;
    }

    CandidateContext PlaceContext(const World& world, EntityId self, const DecisionAgent& agent, std::uint64_t tick,
                                  std::span<const CandidateSlotBinding> slots, const std::optional<Vec3d>& about)
    {
        CandidateContext context;
        context.Querier = self;
        context.Slots = slots;
        context.Seed = (static_cast<std::uint64_t>(self.Index) << 32) ^ agent.Decisions;
        context.Tick = tick;
        if (const std::optional<ZoneId> zone = PlaceZone(world, self, about))
        {
            context.Navigation.Zone = *zone;
            if (const ZoneNavigation* navigation = FindZoneNavigation(*Use.Runtime, *zone))
                context.Navigation.Capabilities =
                    std::span(Capabilities).first(CollectNavCapabilities(world, self, *navigation, Capabilities));
        }
        if (const NavAgent* nav = world.TryGet<NavAgent>(self))
            if (const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
                context.Navigation.Profile = tags->FindTag(nav->Profile.View());
        return context;
    }

    struct PlaceChoice
    {
        std::optional<DecisionPlace> Place;
        // How the evaluation ended, when one ran, which spends the tick's budget.
        std::optional<CandidateRunResult> Run;
    };

    PlaceChoice ChoosePlace(World& world, EntityId self, const DecisionAgent& agent, const DecisionOptionPlan& plan,
                            const ObservationMemoryEntry* target, std::uint64_t tick, DecisionRecord& record)
    {
        CandidateEvaluator* candidates = Use.Candidates ? Use.Candidates() : nullptr;
        const CandidateEvaluation* evaluation = candidates != nullptr ? Bindings.BindPlace(world, plan.Position) : nullptr;
        if (evaluation == nullptr)
            return {};
        const DecisionSlotQuery query{ world, self, agent, target,
                                       target != nullptr ? target->Position : agent.ContactPosition,
                                       target != nullptr ? target->Facing : agent.ContactFacing };
        const std::span<const CandidateSlotBinding> slots = Slots.Bind(*evaluation, query);

        const CandidateTraceLevel level = Drawing ? CandidateTraceLevel::Full : CandidateTraceLevel::Summary;
        if (!record.Places || record.Places->Level() != level)
            record.Places.emplace(level, Drawing ? 128u : 0u);
        const std::optional<Vec3d> about = target != nullptr || agent.Engaged ? std::optional(query.Known) : std::nullopt;
        const CandidateRunResult result = candidates->Evaluate(
            *evaluation, PlaceContext(world, self, agent, tick, slots, about), Places, Results, &*record.Places);
        if (result.Status != CandidateRunStatus::Success || Results.Entries().empty())
            return { .Place = std::nullopt, .Run = result };
        const CandidateResultEntry& best = Results.Entries().front();
        return { .Place = DecisionPlace{ .Position = best.Position, .Score = best.Score }, .Run = result };
    }

    const ObservationMemoryEntry* ChooseTarget(const World& world, const BoundDecisionProfile& runtime,
                                               const ObservationMemory& memory, const Vec3d& position) const
    {
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        if (tags == nullptr || !runtime.Hostile.IsValid())
            return nullptr;
        const ObservationMemoryEntry* chosen = nullptr;
        float nearest = 0.0f;
        for (std::uint32_t index = 0; index < memory.Count; ++index)
        {
            const ObservationMemoryEntry& entry = memory.Entries[index];
            if (!entry.Subject.IsValid() || !world.IsAlive(entry.Subject))
                continue;
            const GameplayTagContainer* held = world.TryGet<GameplayTagContainer>(entry.Subject);
            if (held == nullptr || !held->HasDescendantOf(*tags, runtime.Hostile))
                continue;
            const float distance = (entry.Position - position).SqrMagnitude();
            if (chosen == nullptr || distance < nearest)
            {
                chosen = &entry;
                nearest = distance;
            }
        }
        return chosen;
    }

    std::span<const EntityId> MembersOf(const World& world, GameplayTagId group)
    {
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        if (tags == nullptr)
            return {};
        const std::uint64_t walked = Roster.Walks();
        const std::span<const EntityId> members = Roster.Members(world, group, *tags);
        Spent.GroupCounts += Roster.Walks() - walked;
        return members;
    }

    std::uint32_t GroupSize(const World& world)
    {
        return static_cast<std::uint32_t>(MembersOf(world, Group).size());
    }

    std::uint32_t ClaimCapacityFor(const World& world, const DecisionOptionPlan& plan)
    {
        return ClaimCapacity(plan.Claim.Count, plan.Claim.Share, GroupSize(world));
    }

    void ReleaseClaim(World& world, EntityId self, DecisionAgent& agent)
    {
        if (agent.ClaimOption == kNoDecisionOption)
            return;
        if (ClaimBoard* board = world.TryGetResource<ClaimBoard>())
            board->ReleaseAll(LeaseOwner{ self, kClaimKey });
        agent.ClaimOption = kNoDecisionOption;
    }

    // Ruled out: an option that cannot be used, that the agent is not granted, or whose claim others have filled.
    std::uint64_t Unavailable(World& world, EntityId self, BoundDecisionProfile& runtime, const DecisionAgent& agent)
    {
        std::uint64_t unavailable = agent.Unavailable;
        const ClaimBoard* board = world.TryGetResource<ClaimBoard>();
        for (std::uint32_t index = 0; index < runtime.Options.size(); ++index)
        {
            const BoundDecisionOption& candidate = runtime.Options[index];
            if (!candidate.Usable || !Bindings.IsGranted(world, self, runtime, index))
            {
                unavailable |= Bit(index);
                continue;
            }
            const GameplayTagId claim = candidate.ClaimTag;
            if (claim.IsValid() && Group.IsValid() && board != nullptr && !board->Holds(world, Group, claim, self)
                && board->Count(world, Group, claim) >= ClaimCapacityFor(world, *candidate.Plan))
                unavailable |= Bit(index);
        }
        return unavailable;
    }

    void Gather(const BoundDecisionProfile& runtime, const DecisionMoment& moment)
    {
        InputValues.clear();
        for (const DecisionInput* read : runtime.Inputs)
            InputValues.push_back(read != nullptr ? (*read)(moment) : 0.0f);
        EntityValues.clear();
        for (const DecisionEntityRole role : runtime.Entities)
            EntityValues.push_back(role == DecisionEntityRole::Self     ? moment.Self
                                   : role == DecisionEntityRole::Target ? moment.Agent.Target
                                                                        : EntityId{});
    }

    void Stop(World& world, EntityId self, DecisionAgent& agent)
    {
        if (Hooks.Stopped)
            Hooks.Stopped(world, self);
        if (agent.Running.IsValid())
            Request(world, AbilityRequestKind::Cancel, self, agent.Running);
        agent.Running = {};
        agent.Option = kNoDecisionOption;
        agent.HasDestination = false;
    }

    void Track(World& world, EntityId self, DecisionAgent& agent, const BoundDecisionProfile& runtime,
               const ObservationMemoryEntry* target, const Vec3d& position)
    {
        if (target != nullptr && !agent.Engaged && Hooks.TargetFound)
            Hooks.TargetFound(world, self);
        agent.Target = target != nullptr ? target->Subject : EntityId{};
        if (target != nullptr)
            UpdateContact(agent, *target, world, self);
        Group = GroupOf(world, self);
        if (Hooks.Prepare)
            Hooks.Prepare(world, self, agent, target, position);
        const SelectionTable& table = *runtime.BoundTable();
        if (agent.Option < runtime.Options.size() && agent.Running.IsValid() && !IsAbilityLive(world, self, agent.Running))
        {
            if (Hooks.OptionEnded)
                Hooks.OptionEnded(world, self, table.Options()[agent.Option].Name);
            agent.Option = kNoDecisionOption;
            agent.Running = {};
        }
        if (agent.PlaceOption != kNoDecisionOption && PlaceStale(runtime, agent, target, position))
            agent.PositionQuality = 0.0f;
    }

    // False when every place the claim holds is taken.
    bool TakeClaim(World& world, EntityId self, DecisionAgent& agent, BoundDecisionOption& option, std::uint32_t index)
    {
        if (agent.ClaimOption == index)
            return true;
        ReleaseClaim(world, self, agent);
        const GameplayTagId claim = option.ClaimTag;
        ClaimBoard* claims = world.TryGetResource<ClaimBoard>();
        if (!claim.IsValid() || !Group.IsValid() || claims == nullptr)
            return true;
        if (!claims->Take(world, Group, claim, LeaseOwner{ self, kClaimKey }, ClaimCapacityFor(world, *option.Plan)))
            return false;
        agent.ClaimOption = index;
        return true;
    }

    static void RuleOut(DecisionAgent& agent, const BoundDecisionProfile& runtime, std::uint32_t option)
    {
        agent.Unavailable |= Bit(option);
        agent.UnavailableSeconds = runtime.Profile.UnavailableSeconds;
        agent.UntilDecision = 0.0f;
    }

    void HearRefusals(World& world)
    {
        if (const AbilityRequestRefusals* refusals = std::as_const(world).TryGetResource<AbilityRequestRefusals>())
            for (const AbilityRequestRefusal& refusal : refusals->LastPass)
                HearRefusal(world, refusal);
    }

    // An option refused its first start never ran, so it has not ended. One refused a start in a new place
    // ran in the old one until it was cancelled for this start.
    void HearRefusal(World& world, const AbilityRequestRefusal& refusal)
    {
        const DecisionAgent* asked =
            world.IsAlive(refusal.Actor) ? std::as_const(world).TryGet<DecisionAgent>(refusal.Actor) : nullptr;
        if (asked == nullptr || asked->Running != refusal.Ability || IsAbilityLive(world, refusal.Actor, refusal.Ability))
            return;
        const BoundDecisionProfile* runtime = Bindings.Find(ProfileOf(world, refusal.Actor));
        const DecisionOptionPlan* plan = runtime != nullptr ? runtime->PlanOf(asked->Option) : nullptr;
        if (plan == nullptr)
            return;
        DecisionRecord& record = RecordFor(refusal.Actor);
        record.Profile = runtime;
        record.Refused = std::format("{} could not start: {}", plan->Option, AbilityRefusalName(refusal.Reason));
        DecisionAgent& agent = *world.TryGet<DecisionAgent>(refusal.Actor);
        RuleOut(agent, *runtime, agent.Option);
        const bool ranBefore = agent.OptionSeconds > 0.0f;
        ReleaseClaim(world, refusal.Actor, agent);
        agent.HasDestination = false;
        agent.PlaceOption = kNoDecisionOption;
        agent.Option = kNoDecisionOption;
        agent.Running = {};
        if (ranBefore && Hooks.OptionEnded)
            Hooks.OptionEnded(world, refusal.Actor, plan->Option);
    }

    // False when the option must wait: for the tick's budget, or for somewhere to go.
    bool Place(World& world, EntityId self, DecisionAgent& agent, const BoundDecisionProfile& runtime, std::uint32_t index,
               const ObservationMemoryEntry* target, const Vec3d& position, std::uint64_t tick, std::uint32_t budget,
               DecisionRecord& record)
    {
        const SelectionTable& table = *runtime.BoundTable();
        const DecisionOptionPlan& plan = *runtime.Options[index].Plan;
        if (WeighedThisTick >= budget)
        {
            ++Spent.PlaceWaits;
            Waiters.push_back({ .Entity = self, .Option = index, .Target = target != nullptr ? target->Subject : EntityId{},
                                .TargetAt = target != nullptr ? target->Position : agent.ContactPosition });
            record.Note = "waiting for a position run";
            return false;
        }
        const DecisionOptionPlan* placed = agent.HasDestination ? runtime.PlanOf(agent.PlaceOption) : nullptr;
        if (placed != nullptr && placed->MarksVisited && FlatDistance(agent.Destination, position) <= kVisitedMetres)
            Visited.Record(Group, agent.Destination, Now);
        const PlaceChoice choice = ChoosePlace(world, self, agent, plan, target, tick, record);
        // One that generated nothing still cost its start.
        WeighedThisTick += choice.Run ? std::max(choice.Run->Weighed, 1u) : 0u;
        if (!choice.Place)
        {
            if (choice.Run)
                record.LastFailedPlaces = record.Places;
            RuleOut(agent, runtime, index);
            record.Note = std::format("{} found nowhere to go: {}", table.Options()[index].Name,
                                      choice.Run ? CandidateRunStatusName(choice.Run->Status) : "its place evaluation cannot run");
            return false;
        }
        agent.HasDestination = true;
        agent.Destination = choice.Place->Position;
        agent.PositionQuality = choice.Place->Score;
        agent.PlaceOption = index;
        agent.DestinationTarget = target != nullptr ? target->Position : agent.ContactPosition;
        agent.DestinationSeconds = 0.0f;
        return true;
    }

    void GoToLastSeen(DecisionAgent& agent, const ObservationMemoryEntry* target)
    {
        agent.HasDestination = target != nullptr || agent.Engaged;
        agent.Destination = target != nullptr ? target->Position : agent.ContactPosition;
        agent.PositionQuality = 0.0f;
        agent.PlaceOption = kNoDecisionOption;
        agent.DestinationTarget = agent.Destination;
        agent.DestinationSeconds = 0.0f;
    }

    void Execute(World& world, EntityId self, DecisionAgent& agent, const BoundDecisionOption& option, std::uint32_t index,
                 std::string_view name, bool changed, DecisionRecord& record)
    {
        if (agent.Running.IsValid())
            Request(world, AbilityRequestKind::Cancel, self, agent.Running);
        if (Hooks.OptionChosen)
            Hooks.OptionChosen(world, self, name, changed);
        Request(world, AbilityRequestKind::Activate, self, option.Ability);
        agent.Running = option.Ability;
        if (changed)
            agent.OptionSeconds = 0.0f;
        agent.Option = index;
        record.Note = std::format("{} {}", changed ? "chose" : "moved", name);
    }

    void Act(World& world, EntityId self, DecisionAgent& agent, BoundDecisionProfile& runtime, std::uint32_t index,
             const ObservationMemoryEntry* target, const Vec3d& position, std::uint64_t tick, std::uint32_t budget,
             DecisionRecord& record)
    {
        const std::string& name = runtime.BoundTable()->Options()[index].Name;
        BoundDecisionOption& option = runtime.Options[index];
        const DecisionOptionPlan& plan = *option.Plan;
        const bool changed = index != agent.Option;
        if (!changed && (plan.Position.empty() || !PlaceStale(runtime, agent, target, position)))
        {
            record.Note = "holding " + name;
            return;
        }
        if (changed && !TakeClaim(world, self, agent, option, index))
        {
            agent.UntilDecision = 0.0f;
            record.Note = std::format("{} is fully claimed", name);
            return;
        }
        if (!plan.Position.empty())
        {
            if (WaitsFor(self, index))
            {
                record.Note = "waiting for a position run";
                return;
            }
            if (!Place(world, self, agent, runtime, index, target, position, tick, budget, record))
                return;
        }
        else if (plan.ToLastSeen)
            GoToLastSeen(agent, target);
        Execute(world, self, agent, option, index, name, changed, record);
    }

    void Decide(World& world, const DecidingAgent& due, std::uint64_t tick, std::uint32_t budget)
    {
        const EntityId self = due.Entity;
        DecisionAgent& agent = *due.Agent;
        BoundDecisionProfile* runtime = Bindings.Bind(world, ProfileOf(world, self));
        if (runtime == nullptr)
            return;
        const SelectionTable& table = *runtime->BoundTable();
        DecisionRecord& record = RecordFor(self);
        record.Profile = runtime;
        if (agent.Decisions == 0)
            Bindings.WarnIfBlindToHostile(world, self, *runtime);
        ++agent.Decisions;
        ++Spent.Decisions;

        const ObservationMemoryEntry* target = ChooseTarget(world, *runtime, *due.Memory, due.Position);
        Track(world, self, agent, *runtime, target, due.Position);
        Gather(*runtime, DecisionMoment{ self, agent, due.Position, target });
        const std::uint64_t unavailable = Unavailable(world, self, *runtime, agent);
        const std::optional<std::uint32_t> current =
            agent.Option < runtime->Options.size() ? std::optional(agent.Option) : std::nullopt;
        const SelectionEvaluator evaluator(world, Use.Queries);
        const SelectionResult result = evaluator.Evaluate(
            table,
            SelectionContext{ .Entities = EntityValues, .Inputs = InputValues, .Current = current,
                              .CurrentSeconds = agent.OptionSeconds, .Unavailable = unavailable,
                              .Seed = SelectionSeed(self, agent) },
            Selection, &record.Trace);
        if (result.Status != SelectionStatus::Success || !WaitsFor(self, result.Option))
            StopWaiting(self);
        if (result.Status != SelectionStatus::Success)
        {
            ReleaseClaim(world, self, agent);
            Stop(world, self, agent);
            record.Note = result.Status == SelectionStatus::NoneQualified ? "no option qualifies" : "context missing";
            return;
        }
        Act(world, self, agent, *runtime, result.Option, target, due.Position, tick, budget, record);
    }

    // Its clocks run every tick; whether it may decide is the game's say and
    // whether the option it holds lets go, and whether it is due the stagger's.
    // Nothing when the game leaves it alone this tick.
    std::optional<LiveAgent> Advance(World& world, const DecidingAgent& seen, float elapsed, bool frozen)
    {
        const EntityId entity = seen.Entity;
        DecisionAgent& agent = *seen.Agent;
        const ObservationMemory& memory = *seen.Memory;
        if (!agent.Started)
        {
            agent.Started = true;
            if (const DecisionProfile* profile = ProfileOf(world, entity))
                agent.UntilDecision = Stagger(entity) * profile->DecisionSeconds;
        }
        const DecisionTurn turn = Hooks.Turn ? Hooks.Turn(world, entity, elapsed) : DecisionTurn::Decide;
        if (turn == DecisionTurn::Skip)
            return std::nullopt;
        Tick(agent, elapsed);
        if (const ObservationMemoryEntry* known = FindRemembered(memory, agent.Target))
            UpdateContact(agent, *known, world, entity);
        const BoundDecisionProfile* resolved = Bindings.Find(ProfileOf(world, entity));
        const DecisionOptionPlan* underway = resolved != nullptr ? resolved->PlanOf(agent.Option) : nullptr;
        const bool committed = underway != nullptr && underway->Commits && IsAbilityLive(world, entity, agent.Running);
        const bool held = frozen || turn == DecisionTurn::Hold;
        // A held agent lets its decisions go by, so a group released together is not all due at once.
        if (held && agent.UntilDecision <= 0.0f)
            RestartClock(world, entity, agent);
        const bool mayDecide = !held && !committed;
        return LiveAgent{ .Agent = seen, .MayDecide = mayDecide, .Ready = mayDecide && agent.UntilDecision <= 0.0f };
    }

    void RestartClock(const World& world, EntityId entity, DecisionAgent& agent) const
    {
        if (const DecisionProfile* profile = ProfileOf(world, entity))
            agent.UntilDecision = NextDecisionIn(agent.UntilDecision, profile->DecisionSeconds);
    }

    [[nodiscard]] bool WaitsFor(EntityId entity, std::uint32_t option) const
    {
        return std::ranges::any_of(Waiters, [&](const PlaceWaiter& waiter) {
            return waiter.Entity == entity && waiter.Option == option;
        });
    }

    void StopWaiting(EntityId entity)
    {
        std::erase_if(Waiters, [&](const PlaceWaiter& waiter) { return waiter.Entity == entity; });
    }

    LiveAgent* FindLiveAgent(EntityId entity)
    {
        const auto found =
            std::ranges::lower_bound(LiveAgents, entity, {}, [](const LiveAgent& seen) { return seen.Agent.Entity; });
        return found != LiveAgents.end() && found->Agent.Entity == entity ? &*found : nullptr;
    }

    // A waiter's choice no longer stands once its option is ruled out, it would
    // choose another target, or its target has moved as far as would make a
    // chosen place stale.
    bool StillWantsPlace(const World& world, const PlaceWaiter& waiter, const LiveAgent& seen)
    {
        const BoundDecisionProfile* runtime = Bindings.Find(ProfileOf(world, waiter.Entity));
        const DecisionOptionPlan* plan = runtime != nullptr ? runtime->PlanOf(waiter.Option) : nullptr;
        if (plan == nullptr || (seen.Agent.Agent->Unavailable & Bit(waiter.Option)) != 0)
            return false;
        const ObservationMemoryEntry* target = ChooseTarget(world, *runtime, *seen.Agent.Memory, seen.Agent.Position);
        const EntityId chosen = target != nullptr ? target->Subject : EntityId{};
        return chosen == waiter.Target && !TargetMovedPast(*plan, target, waiter.TargetAt);
    }

    // Drops waiters the pass did not see or whose choice no longer stands; those
    // decide afresh this tick. The rest still decide on their own clocks, and
    // keep their turn while they choose the same option.
    void DropStaleWaiters(const World& world)
    {
        std::erase_if(Waiters, [&](const PlaceWaiter& waiter) {
            LiveAgent* seen = FindLiveAgent(waiter.Entity);
            if (seen == nullptr)
                return true;
            if (!StillWantsPlace(world, waiter, *seen))
            {
                seen->Agent.Agent->UntilDecision = 0.0f;
                seen->Ready = seen->MayDecide;
                return true;
            }
            return false;
        });
    }

    // Those where a focus is first, then the rest, oldest first within each,
    // while the budget lasts; one that may not decide this tick keeps its turn.
    void ServeWaiters(World& world, const FixedLogicContext& ctx, std::uint32_t budget)
    {
        const FocusPartitions* focus = world.TryGetResource<FocusPartitions>();
        for (const bool focused : { true, false })
            for (std::size_t index = 0; index < Waiters.size() && WeighedThisTick < budget;)
            {
                LiveAgent& seen = *FindLiveAgent(Waiters[index].Entity);
                const bool inFocus =
                    focus != nullptr && focus->Partitions.Contains(world.GetEntityPartition(seen.Agent.Entity));
                if (!seen.MayDecide || inFocus != focused)
                {
                    ++index;
                    continue;
                }
                Waiters.erase(Waiters.begin() + static_cast<std::ptrdiff_t>(index));
                seen.Ready = false;
                RestartClock(world, seen.Agent.Entity, *seen.Agent.Agent);
                Decide(world, seen.Agent, ctx.Time.TickIndex, budget);
            }
    }
};

DecisionAgents::DecisionAgents(Services services, DecisionHooks hooks)
    : Impl(std::make_unique<State>(services, std::move(hooks)))
{
}

DecisionAgents::~DecisionAgents() = default;

void DecisionAgents::RegisterInput(std::string name, DecisionInput input)
{
    Impl->Bindings.RegisterInput(std::move(name), std::move(input));
}

void DecisionAgents::RegisterSlot(std::string name, DecisionSlot slot)
{
    Impl->Slots.Register(std::move(name), std::move(slot));
}

void DecisionAgents::Close()
{
    Impl->Records.clear();
    Impl->Waiters.clear();
    Impl->Visited.Clear();
    Impl->Bindings.Close();
}

void DecisionAgents::Run(FixedLogicContext& ctx, const DecisionRunSettings& settings)
{
    World& world = ctx.Entities;
    State& state = *Impl;
    if (!world.IsRegistered<DecisionAgent>() || !world.IsRegistered<ObservationMemory>() || !IsSimulationAuthority(world)
        || state.Use.Assets == nullptr)
        return;
    const auto started = std::chrono::steady_clock::now();
    const float elapsed = static_cast<float>(ctx.Time.DeltaSeconds);
    state.Now += elapsed;
    state.WeighedThisTick = 0;
    state.Drawing = settings.Drawing;
    state.Roster.Clear(&ctx.Partitions);

    state.Bindings.ForgetMatches();
    state.HearRefusals(world);
    state.LiveAgents.clear();
    state.Agents.In(world).ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        auto agents = view.template Write<DecisionAgent>();
        const auto memories = view.template Read<ObservationMemory>();
        const auto transforms = view.template Read<WorldTransform>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
        {
            const DecidingAgent agent{ view.Entity(row), &agents[row], &memories[row], transforms[row].Value.Position };
            if (const std::optional<LiveAgent> seen = state.Advance(world, agent, elapsed, settings.Frozen))
                state.LiveAgents.push_back(*seen);
        }
    });
    std::ranges::sort(state.LiveAgents, {}, [](const LiveAgent& seen) { return seen.Agent.Entity; });
    state.DropStaleWaiters(world);
    state.ServeWaiters(world, ctx, settings.PlaceWork);
    for (const LiveAgent& seen : state.LiveAgents)
    {
        if (!seen.Ready)
            continue;
        const DecidingAgent& due = seen.Agent;
        state.RestartClock(world, due.Entity, *due.Agent);
        state.Decide(world, due, ctx.Time.TickIndex, settings.PlaceWork);
    }
    state.Bindings.ForgetMatches();
    state.Spent.Waiting = static_cast<std::uint32_t>(state.Waiters.size());
    std::erase_if(state.Records, [&](const DecisionRecord& record) { return !world.IsAlive(record.Agent); });

    if (settings.Drawing || state.WasDrawing)
        DrawDecisions(world, settings, state.Records);
    state.WasDrawing = settings.Drawing;

    const double cost = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    ++state.Spent.Ticks;
    state.Spent.Seconds += cost;
    state.Spent.WorstSeconds = std::max(state.Spent.WorstSeconds, cost);
}

bool DecisionAgents::HasBound(const DecisionProfile& profile) const
{
    return Impl->Bindings.Find(&profile) != nullptr;
}

std::string_view DecisionAgents::OptionName(const World& world, const DecisionProfile& profile, std::uint32_t option)
{
    const BoundDecisionProfile* runtime = Impl->Bindings.Bind(world, &profile);
    const SelectionTable* table = runtime != nullptr ? runtime->BoundTable() : nullptr;
    return table != nullptr && option < table->Options().size() ? std::string_view(table->Options()[option].Name)
                                                                : std::string_view{};
}

std::span<const EntityId> DecisionAgents::GroupMembers(const World& world, GameplayTagId group)
{
    return Impl->MembersOf(world, group);
}

GameplayTagId DecisionAgents::GroupOf(const World& world, EntityId agent)
{
    const ObservationSharing* sharing =
        world.IsRegistered<ObservationSharing>() ? world.TryGet<ObservationSharing>(agent) : nullptr;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    return sharing != nullptr && tags != nullptr ? tags->FindTag(sharing->Group.View()) : GameplayTagId{};
}

std::string DecisionAgents::Describe(EntityId agent) const
{
    const auto found = std::ranges::find(Impl->Records, agent, &DecisionRecord::Agent);
    return found != Impl->Records.end() ? DescribeDecision(*found) : "no decision yet";
}

DecisionRunStats DecisionAgents::Stats() const
{
    return Impl->Spent;
}

std::string DecisionAgents::DescribeCost() const
{
    const DecisionRunStats& spent = Impl->Spent;
    const double ticks = static_cast<double>(std::max<std::uint64_t>(spent.Ticks, 1));
    return std::format("decision cost: mean {:.4f} ms, worst {:.4f} ms a tick over {} ticks; {:.2f} decisions, {:.2f} "
                       "waits for a place run and {:.2f} group counts a tick",
                       spent.Seconds / ticks * 1000.0, spent.WorstSeconds * 1000.0, spent.Ticks,
                       static_cast<double>(spent.Decisions) / ticks, static_cast<double>(spent.PlaceWaits) / ticks,
                       static_cast<double>(spent.GroupCounts) / ticks);
}

void ForgetDecisionPlace(World& world, EntityId agent)
{
    DecisionAgent* decisions = world.IsRegistered<DecisionAgent>() ? world.TryGet<DecisionAgent>(agent) : nullptr;
    if (decisions == nullptr)
        return;
    if (ClaimBoard* board = world.TryGetResource<ClaimBoard>())
        board->ReleaseAll(LeaseOwner{ agent, kClaimKey });
    const std::uint32_t option = decisions->Option;
    const AbilityId running = decisions->Running;
    *decisions = DecisionAgent{};
    decisions->Option = option;
    decisions->Running = running;
}
