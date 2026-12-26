#include <logic/decision/DecisionAgentSystem.h>

#include "DecisionBindings.h"
#include "DecisionRecord.h"
#include "DecisionTransition.h"
#include "VisitedPlaces.h"

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityRequestQueue.h>
#include <abilities/AbilityRequestRefusals.h>
#include <app/GameContexts.h>
#include <ecs/CachedQuery.h>
#include <ecs/World.h>
#include <gameplay_tags/EntityMatch.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/Claims.h>
#include <logic/decision/DecisionAllies.h>
#include <navigation/NavAgent.h>
#include <navigation/NavRouteFollowing.h>
#include <navigation/NavTraversal.h>
#include <navigation/ZoneNavigation.h>
#include <perception/ObservationSharing.h>
#include <perception/PerceptionFrame.h>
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
#include <cassert>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>

namespace
{
    // The golden ratio's fraction: the fractional parts of its multiples spread evenly over 0 to 1, however many.
    constexpr double kStaggerStep = 0.6180339887498949;
    // Within this of a step, the step counts as reached.
    constexpr float kArrivedMetres = 1.0f;
    // Within this of a visited place, it counts as reached.
    constexpr float kVisitedMetres = 2.5f;
    // The holder key an agent's one claim is held under.
    constexpr std::uint64_t kClaimKey = 1;

    void ReleaseClaim(World& world, EntityId agent)
    {
        if (ClaimBoard* board = world.TryGetResource<ClaimBoard>())
            board->ReleaseAll(LeaseOwner{ agent, kClaimKey });
    }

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
        const DecisionProfile* Profile = nullptr;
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
        agent.StateSeconds += elapsed;
        agent.OptionSeconds += elapsed;
        agent.SinceTactics.Advance(elapsed);
        agent.DestinationSeconds += elapsed;
        agent.SecondsSinceContact += elapsed;
        agent.SecondsSinceSeen += elapsed;
        agent.SecondsUnseenByTarget += elapsed;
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

    bool TargetMovedPast(const DecisionAction& action, const ObservationMemoryEntry* target, const Vec3d& chosenFor)
    {
        return target != nullptr && (target->Position - chosenFor).Magnitude() > action.RepositionDistance;
    }

    [[nodiscard]] DecisionOption ToldToGame(const BoundDecisionOption& option)
    {
        return { .Name = option.Name, .Tags = option.Tags };
    }

    [[nodiscard]] bool AbilityEnded(const World& world, EntityId self, const DecisionAgent& agent,
                                    const BoundDecisionProfile& runtime)
    {
        return agent.Option < runtime.Options.size() && agent.Running.IsValid() && !IsAbilityLive(world, self, agent.Running);
    }

    // Held to the option it runs, until an exit takes it out of the state that lists it.
    [[nodiscard]] bool IsCommitted(const World& world, EntityId self, const DecisionAgent& agent,
                                   const BoundDecisionProfile& runtime)
    {
        const BoundDecisionState* state = runtime.Graph.At(agent.State);
        const DecisionAction* underway = runtime.ActionOf(agent.Option);
        const bool left = state != nullptr && !state->Tactics.Contains(agent.Option);
        return !left && underway != nullptr && underway->Commits && IsAbilityLive(world, self, agent.Running);
    }

    // Committed, with no exit that could cut it short.
    [[nodiscard]] bool IsHeld(const World& world, EntityId self, const DecisionAgent& agent,
                              const BoundDecisionProfile& runtime)
    {
        const BoundDecisionState* state = runtime.Graph.At(agent.State);
        return IsCommitted(world, self, agent, runtime) && (state == nullptr || !state->Interruptible);
    }

    // Its ability has ended, and what it does next was waiting for that: the ability committed, or an exit is taken on it.
    [[nodiscard]] bool EndedWhatItWaitedFor(const World& world, EntityId self, const DecisionAgent& agent,
                                            const BoundDecisionProfile& runtime)
    {
        if (!AbilityEnded(world, self, agent, runtime))
            return false;
        const DecisionAction* ended = runtime.ActionOf(agent.Option);
        const BoundDecisionState* state = runtime.Graph.At(agent.State);
        return (ended != nullptr && ended->Commits)
            || (state != nullptr && std::ranges::any_of(state->Exits, [&](const BoundDecisionExit& exit) {
                   return exit.On == DecisionExitEvent::Done && (!exit.Tactic || *exit.Tactic == agent.Option);
               }));
    }

    // Whether its tactic's file has been edited to run or claim something else since the decision `last` is of.
    [[nodiscard]] bool ChangedSince(const DecisionRecord& last, std::uint32_t option)
    {
        const std::vector<BoundDecisionOption>& options = last.Profile->Options;
        return option < options.size() && options[option].ChangedIn > last.Revision;
    }

    // The option of `to` with the name, ability and claim that `option` had when the decision `last` is of was made.
    [[nodiscard]] std::uint32_t FindSameOption(const DecisionRecord& last, const BoundDecisionProfile& to,
                                               std::uint32_t option)
    {
        const std::vector<BoundDecisionOption>& had = last.Profile->Options;
        if (option >= had.size() || ChangedSince(last, option))
            return kNoDecisionOption;
        const auto same = std::ranges::find_if(to.Options, [&](const BoundDecisionOption& candidate) {
            return candidate.QualifiedName == had[option].QualifiedName && RunsTheSame(candidate.Action, had[option].Action);
        });
        return same != to.Options.end() ? static_cast<std::uint32_t>(same - to.Options.begin()) : kNoDecisionOption;
    }

    [[nodiscard]] std::uint32_t FindSameState(const DecisionStateGraph& from, const DecisionStateGraph& to,
                                              std::uint32_t state)
    {
        const BoundDecisionState* was = from.At(state);
        if (was == nullptr)
            return kNoDecisionState;
        const auto same = std::ranges::find(to.States, was->Name, &BoundDecisionState::Name);
        return same != to.States.end() ? static_cast<std::uint32_t>(same - to.States.begin()) : kNoDecisionState;
    }

    // A chosen place stops being worth anything once the target has moved far
    // from where it was when the place was chosen, once it is old, or, for a
    // step, once the agent stands on it.
    bool PlaceStale(const BoundDecisionProfile& runtime, const DecisionAgent& agent, const ObservationMemoryEntry* target,
                    const Vec3d& position)
    {
        const DecisionAction* placed = agent.HasDestination ? runtime.ActionOf(agent.PlaceOption) : nullptr;
        return placed == nullptr || agent.DestinationSeconds > placed->PositionSeconds
            || (placed->ReplaceOnArrival && HasArrived(agent, position, kArrivedMetres))
            || TargetMovedPast(*placed, target, agent.DestinationTarget);
    }
}

struct DecisionAgents::State
{
    State(Services services, DecisionHooks hooks)
        : Use(std::move(services))
        , Hooks(std::move(hooks))
        , Bindings(Use, Places)
    {
    }

    Services Use;
    DecisionHooks Hooks;
    // Sized for the largest place run content asks for: a search floods far.
    CandidateScratch Places{ CandidateLimits{ .MaxCandidates = 256, .MaxCriteria = 16, .MaxReachableRegions = 4096 } };
    CandidateResultBuffer Results{ 4 };
    DecisionBindings Bindings;
    std::array<GameplayTagId, kNavMaxTraversalKinds> Capabilities{};
    bool Drawing = false;
    CachedQuery<Query<Write<DecisionAgent>, Read<ObservationMemory>, Read<WorldTransform>>> Agents;
    // In the order of their agents.
    std::vector<DecisionRecord> Records;
    SelectionScratch Selection;
    std::vector<LiveAgent> LiveAgents;
    std::vector<EntityId> Targets;
    // Oldest first: the order place runs go to agents that found the budget spent.
    std::vector<PlaceWaiter> Waiters;
    GameplayTagId Group;
    std::uint32_t WeighedThisTick = 0;
    bool WasDrawing = false;
    // Each group's members, walked once a pass.
    GroupRoster Roster;
    DecisionRunStats Spent;

    // Null for an agent that has not decided.
    [[nodiscard]] DecisionRecord* FindRecord(EntityId agent)
    {
        const auto found = std::ranges::lower_bound(Records, agent, {}, &DecisionRecord::Agent);
        return found != Records.end() && found->Agent == agent ? &*found : nullptr;
    }

    DecisionRecord& RecordFor(EntityId agent)
    {
        if (DecisionRecord* record = FindRecord(agent))
            return *record;
        const auto place = std::ranges::upper_bound(Records, agent, {}, &DecisionRecord::Agent);
        return *Records.insert(place, DecisionRecord{ .Agent = agent });
    }

    // `profile` as bound, if the state and options `agent` holds are of it. Null once that is another, or an
    // edit of its own or of the tactic it runs, until its next decision moves it there.
    [[nodiscard]] const BoundDecisionProfile* SettledProfile(const World& world, EntityId agent,
                                                             const DecisionProfile* profile)
    {
        const BoundDecisionProfile* given = Bindings.Find(profile);
        const DecisionRecord* record = FindRecord(agent);
        if (record == nullptr || given == nullptr)
            return given;
        const DecisionAgent* decisions = world.TryGet<DecisionAgent>(agent);
        const bool settled = record->Profile == given && !ChangedSince(*record, decisions->Option);
        return settled ? given : nullptr;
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
                                  const std::optional<Vec3d>& about)
    {
        CandidateContext context;
        context.Querier = self;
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

    PlaceChoice ChoosePlace(World& world, EntityId self, const DecisionAgent& agent, const DecisionAction& action,
                            std::uint64_t tick, DecisionRecord& record)
    {
        CandidateEvaluator* candidates = Use.Candidates ? Use.Candidates() : nullptr;
        const CandidateEvaluation* evaluation = candidates != nullptr ? Bindings.BindPlace(world, action) : nullptr;
        if (evaluation == nullptr)
            return {};
        const CandidateTraceLevel level = Drawing ? CandidateTraceLevel::Full : CandidateTraceLevel::Summary;
        if (!record.Places || record.Places->Level() != level)
            record.Places.emplace(level, Drawing ? 128u : 0u);
        const std::optional<Vec3d> about = agent.Engaged ? std::optional(agent.ContactPosition) : std::nullopt;
        const CandidateRunResult result = candidates->Evaluate(
            *evaluation, PlaceContext(world, self, agent, tick, about), Places, Results, &*record.Places);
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
            if (!EntityHoldsTag(world, entry.Subject, runtime.Hostile, *tags))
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

    std::uint32_t GroupSize(const World& world)
    {
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        if (tags == nullptr)
            return 0;
        const std::uint64_t walked = Roster.Walks();
        const std::span<const EntityId> members = Roster.Members(world, Group, *tags);
        Spent.GroupCounts += Roster.Walks() - walked;
        return static_cast<std::uint32_t>(members.size());
    }

    std::uint32_t ClaimCapacityFor(const World& world, const DecisionClaim& claim)
    {
        return ClaimCapacity(claim.Count, claim.Share, GroupSize(world));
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
            if (claim.IsValid() && Group.IsValid() && board != nullptr
                && !board->CanTake(Group, claim, LeaseOwner{ self, kClaimKey },
                                   ClaimCapacityFor(world, candidate.Action.Claim)))
                unavailable |= Bit(index);
        }
        return unavailable;
    }

    void Stop(World& world, EntityId self, DecisionAgent& agent)
    {
        if (Hooks.Stopped)
            Hooks.Stopped(world, self);
        ReleaseClaim(world, self);
        agent.SinceTactics.End();
        if (agent.Running.IsValid())
            Request(world, AbilityRequestKind::Cancel, self, agent.Running);
        agent.Running = {};
        agent.Option = kNoDecisionOption;
        agent.HasDestination = false;
    }

    // The option whose ability has ended since the last decision, if one has.
    std::optional<std::uint32_t> NoteEnded(World& world, EntityId self, DecisionAgent& agent,
                                           const BoundDecisionProfile& runtime)
    {
        if (!AbilityEnded(world, self, agent, runtime))
            return std::nullopt;
        const std::uint32_t ended = agent.Option;
        ReleaseClaim(world, self);
        agent.SinceTactics.End();
        if (Hooks.OptionEnded)
            Hooks.OptionEnded(world, self, ToldToGame(runtime.Options[ended]));
        agent.Option = kNoDecisionOption;
        agent.Running = {};
        return ended;
    }

    // Brings what it knows of its target up to date, and says which option has ended, as NoteEnded does.
    std::optional<std::uint32_t> Track(World& world, EntityId self, DecisionAgent& agent,
                                       const BoundDecisionProfile& runtime, const ObservationMemoryEntry* target,
                                       const Vec3d& position)
    {
        if (target != nullptr && !agent.Engaged && Hooks.TargetFound)
            Hooks.TargetFound(world, self);
        agent.Target = target != nullptr ? target->Subject : EntityId{};
        if (target != nullptr)
            UpdateContact(agent, *target, world, self);
        Group = GroupOf(world, self);
        world.GetResource<DecisionAllies>().BeginDecision();
        const std::optional<std::uint32_t> ended = NoteEnded(world, self, agent, runtime);
        if (agent.PlaceOption != kNoDecisionOption && PlaceStale(runtime, agent, target, position))
            agent.PositionQuality = 0.0f;
        return ended;
    }

    // Given another profile, or an edit of the one it had or of the tactic it runs, it keeps its state and what it runs
    // where the new one has them by the same names, and stops what the new one does not have. `last` is what it had.
    void MoveToProfile(World& world, EntityId self, DecisionAgent& agent, const DecisionRecord& last,
                       const BoundDecisionProfile& to)
    {
        StopWaiting(self);
        (void)NoteEnded(world, self, agent, *last.Profile);
        const std::uint32_t option = FindSameOption(last, to, agent.Option);
        if (option == kNoDecisionOption && agent.Running.IsValid())
            Stop(world, self, agent);
        agent.Option = option;
        agent.PlaceOption = FindSameOption(last, to, agent.PlaceOption);
        agent.State = FindSameState(last.Profile->Graph, to.Graph, agent.State);
        agent.Unavailable = 0;
    }

    // True when the agent has just begun in its profile's start state.
    bool Start(World& world, EntityId self, DecisionAgent& agent, const BoundDecisionProfile& runtime, DecisionRecord& record)
    {
        if (record.Profile != nullptr && (record.Profile != &runtime || ChangedSince(record, agent.Option)))
            MoveToProfile(world, self, agent, record, runtime);
        record.Profile = &runtime;
        record.Revision = runtime.Revision;
        if (runtime.Graph.At(agent.State) != nullptr)
            return false;
        agent.State = runtime.Graph.Start;
        agent.StateSeconds = 0.0f;
        record.Entered = "it starts there";
        return true;
    }

    // The tactic running, or waited to run, may be listed in the state the agent has come to as well: it then
    // carries on under that state's index rather than starting again.
    void CarryOn(EntityId self, DecisionAgent& agent, const BoundDecisionProfile& runtime, std::uint32_t chosen)
    {
        const SelectionGroup& tactics = runtime.Graph.At(agent.State)->Tactics;
        const auto isTheSame = [&](std::uint32_t option) {
            const DecisionAction* action = runtime.ActionOf(option);
            return action != nullptr && !tactics.Contains(option) && *action == *runtime.ActionOf(chosen);
        };
        for (std::uint32_t* held : { &agent.Option, &agent.PlaceOption })
            if (isTheSame(*held))
                *held = chosen;
        for (PlaceWaiter& waiter : Waiters)
            if (waiter.Entity == self && isTheSame(waiter.Option))
                waiter.Option = chosen;
    }

    // The claim follows what the agent runs. Unavailable has ruled out an option with no place left to take.
    void MoveClaimTo(World& world, EntityId self, const BoundDecisionOption& option)
    {
        ClaimBoard* claims = world.TryGetResource<ClaimBoard>();
        if (!option.ClaimTag.IsValid() || !Group.IsValid() || claims == nullptr)
        {
            ReleaseClaim(world, self);
            return;
        }
        [[maybe_unused]] const bool taken = claims->MoveTo(Group, option.ClaimTag, LeaseOwner{ self, kClaimKey },
                                                          ClaimCapacityFor(world, option.Action.Claim));
        assert(taken);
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
        const BoundDecisionProfile* runtime = SettledProfile(world, refusal.Actor, ProfileOf(world, refusal.Actor));
        DecisionRecord* record = FindRecord(refusal.Actor);
        if (runtime == nullptr || record == nullptr || runtime->ActionOf(asked->Option) == nullptr)
            return;
        const BoundDecisionOption& option = runtime->Options[asked->Option];
        record->Refused = std::format("{} could not start: {}", option.Name, AbilityRefusalName(refusal.Reason));
        DecisionAgent& agent = *world.TryGet<DecisionAgent>(refusal.Actor);
        RuleOut(agent, *runtime, agent.Option);
        const bool ranBefore = agent.OptionSeconds > 0.0f;
        ReleaseClaim(world, refusal.Actor);
        agent.HasDestination = false;
        agent.PlaceOption = kNoDecisionOption;
        agent.Option = kNoDecisionOption;
        agent.Running = {};
        if (!ranBefore)
        {
            agent.SinceTactics.Withdraw();
            return;
        }
        agent.SinceTactics.End();
        if (Hooks.OptionEnded)
            Hooks.OptionEnded(world, refusal.Actor, ToldToGame(option));
    }

    // False when the option must wait: for the tick's budget, or for somewhere to go.
    bool Place(World& world, EntityId self, DecisionAgent& agent, const BoundDecisionProfile& runtime, std::uint32_t index,
               const ObservationMemoryEntry* target, const Vec3d& position, std::uint64_t tick, std::uint32_t budget,
               DecisionRecord& record)
    {
        const BoundDecisionOption& option = runtime.Options[index];
        if (WeighedThisTick >= budget)
        {
            ++Spent.PlaceWaits;
            Waiters.push_back({ .Entity = self, .Option = index, .Target = target != nullptr ? target->Subject : EntityId{},
                                .TargetAt = target != nullptr ? target->Position : agent.ContactPosition });
            record.Note = "waiting for a position run";
            return false;
        }
        const DecisionAction* placed = agent.HasDestination ? runtime.ActionOf(agent.PlaceOption) : nullptr;
        if (placed != nullptr && placed->MarksVisited && HasArrived(agent, position, kVisitedMetres))
            world.GetResource<VisitedPlaces>().Record(Group, agent.Destination);
        const PlaceChoice choice = ChoosePlace(world, self, agent, option.Action, tick, record);
        WeighedThisTick += choice.Run ? choice.Run->Weighed : 0u;
        if (!choice.Place)
        {
            if (choice.Run)
                record.LastFailedPlaces = record.Places;
            RuleOut(agent, runtime, index);
            record.Note = std::format("{} found nowhere to go: {}", option.Name,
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
                 bool changed, DecisionRecord& record)
    {
        if (agent.Running.IsValid())
            Request(world, AbilityRequestKind::Cancel, self, agent.Running);
        MoveClaimTo(world, self, option);
        if (Hooks.OptionChosen)
            Hooks.OptionChosen(world, self, ToldToGame(option), changed);
        Request(world, AbilityRequestKind::Activate, self, option.Ability);
        agent.Running = option.Ability;
        if (changed)
        {
            agent.OptionSeconds = 0.0f;
            agent.SinceTactics.End();
            agent.SinceTactics.Begin(option.Tags);
        }
        agent.Option = index;
        record.Note = std::format("{} {}", changed ? "chose" : "moved", option.Name);
    }

    void Act(World& world, EntityId self, DecisionAgent& agent, BoundDecisionProfile& runtime, std::uint32_t index,
             const ObservationMemoryEntry* target, const Vec3d& position, std::uint64_t tick, std::uint32_t budget,
             DecisionRecord& record)
    {
        const BoundDecisionOption& option = runtime.Options[index];
        const DecisionAction& action = option.Action;
        const bool changed = index != agent.Option;
        if (!changed && (action.Position.empty() || !PlaceStale(runtime, agent, target, position)))
        {
            record.Note = "holding " + option.Name;
            return;
        }
        if (!action.Position.empty())
        {
            if (WaitsFor(self, index))
            {
                record.Note = "waiting for a position run";
                return;
            }
            if (!Place(world, self, agent, runtime, index, target, position, tick, budget, record))
                return;
        }
        else if (action.ToLastSeen)
            GoToLastSeen(agent, target);
        Execute(world, self, agent, option, index, changed, record);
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
        const bool started = Start(world, self, agent, *runtime, record);
        if (agent.Decisions == 0)
            Bindings.WarnIfBlindToHostile(world, self, *runtime);
        ++agent.Decisions;
        ++Spent.Decisions;

        const ObservationMemoryEntry* target = ChooseTarget(world, *runtime, *due.Memory, due.Position);
        const std::optional<std::uint32_t> ended = Track(world, self, agent, *runtime, target, due.Position);
        const bool committed = IsCommitted(world, self, agent, *runtime);
        const std::array entities{ self, agent.Target };
        static_assert(entities.size() == kDecisionEntities.size());
        const std::optional<std::uint32_t> current =
            agent.Option < runtime->Options.size() ? std::optional(agent.Option) : std::nullopt;
        SelectionRun run(Use.Queries, table,
                         SelectionContext{ .Entities = entities, .Current = current,
                                           .CurrentSeconds = agent.OptionSeconds,
                                           .Unavailable = Unavailable(world, self, *runtime, agent),
                                           .Seed = SelectionSeed(self, agent) },
                         Selection, &record.Trace);
        record.WeighedIn = agent.State;
        const std::optional<std::uint32_t> exit =
            TakeExit(runtime->Graph, agent, { .Ended = started ? std::nullopt : ended, .Committed = committed }, run, record.Exits);
        record.State = agent.State;
        if (exit)
            record.Entered = DescribeExitTaken(record, *exit);
        else if (committed)
        {
            record.Note = std::format("holding {}, which commits", runtime->Options[agent.Option].Name);
            return;
        }

        const SelectionResult result = run.Choose(runtime->Graph.At(agent.State)->Tactics);
        if (result.Status != SelectionStatus::Success)
        {
            StopWaiting(self);
            Stop(world, self, agent);
            record.Note = "no option qualifies";
            return;
        }
        CarryOn(self, agent, *runtime, result.Option);
        if (!WaitsFor(self, result.Option))
            StopWaiting(self);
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
        const DecisionProfile* profile = ProfileOf(world, entity);
        if (!agent.Started && profile != nullptr)
        {
            agent.Started = true;
            agent.UntilDecision = Stagger(entity) * profile->DecisionSeconds;
        }
        const DecisionTurn turn = Hooks.Turn ? Hooks.Turn(world, entity, elapsed) : DecisionTurn::Decide;
        if (turn == DecisionTurn::Skip)
            return std::nullopt;
        Tick(agent, elapsed);
        if (const ObservationMemoryEntry* known = FindRemembered(memory, agent.Target))
            UpdateContact(agent, *known, world, entity);
        const BoundDecisionProfile* bound = SettledProfile(world, entity, profile);
        if (bound != nullptr && EndedWhatItWaitedFor(world, entity, agent, *bound))
            agent.UntilDecision = std::min(agent.UntilDecision, 0.0f);
        const bool held = bound != nullptr && IsHeld(world, entity, agent, *bound);
        const bool mayDecide = !frozen && turn == DecisionTurn::Decide && !held;
        return LiveAgent{ .Agent = seen, .Profile = profile, .MayDecide = mayDecide,
                          .Ready = mayDecide && agent.UntilDecision <= 0.0f };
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

    void NoteGroups(World& world) const
    {
        DecisionAllies& allies = world.GetResource<DecisionAllies>();
        allies.BeginPass();
        for (const LiveAgent& seen : LiveAgents)
            if (seen.Profile != nullptr)
                allies.Add({ .Entity = seen.Agent.Entity,
                             .Group = GroupOf(world, seen.Agent.Entity),
                             .Profile = seen.Profile,
                             .AllyRadius = seen.Profile->AllyRadius,
                             .At = seen.Agent.Position });
    }

    // Each target's eyes are read once however many agents hunt it.
    void NoteWhoTargetsSee(const World& world)
    {
        Targets.clear();
        for (const LiveAgent& seen : LiveAgents)
            if (seen.Agent.Agent->Target.IsValid())
                Targets.push_back(seen.Agent.Agent->Target);
        std::ranges::sort(Targets);
        const auto repeats = std::ranges::unique(Targets);
        Targets.erase(repeats.begin(), repeats.end());
        const PerceptionFrame* frame = world.TryGetResource<PerceptionFrame>();
        const PerceptionSenses* senses = world.TryGetResource<PerceptionSenses>();
        if (frame == nullptr || senses == nullptr)
            return;
        for (const EntityId target : Targets)
            if (const SenseScan* scan = frame->ScanOf(target, senses->Sight))
                for (const Observation& observed : frame->ObservationsOf(*scan))
                    if (LiveAgent* agent = FindLiveAgent(observed.Subject); agent != nullptr && agent->Agent.Agent->Target == target)
                        agent->Agent.Agent->SecondsUnseenByTarget = 0.0f;
    }

    // A waiter's choice no longer stands once its option is ruled out, it would
    // choose another target, or its target has moved as far as would make a
    // chosen place stale.
    bool StillWantsPlace(const World& world, const PlaceWaiter& waiter, const LiveAgent& seen)
    {
        const BoundDecisionProfile* runtime = SettledProfile(world, waiter.Entity, seen.Profile);
        const DecisionAction* action = runtime != nullptr ? runtime->ActionOf(waiter.Option) : nullptr;
        if (action == nullptr || (seen.Agent.Agent->Unavailable & Bit(waiter.Option)) != 0)
            return false;
        const ObservationMemoryEntry* target = ChooseTarget(world, *runtime, *seen.Agent.Memory, seen.Agent.Position);
        const EntityId chosen = target != nullptr ? target->Subject : EntityId{};
        return chosen == waiter.Target && !TargetMovedPast(*action, target, waiter.TargetAt);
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

void DecisionAgents::Close()
{
    Impl->Records.clear();
    Impl->Waiters.clear();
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
    world.EnsureResource<VisitedPlaces>();
    world.GetResource<VisitedPlaces>().Advance(elapsed);
    world.EnsureResource<DecisionAllies>();
    state.WeighedThisTick = 0;
    state.Drawing = settings.Drawing;
    state.Roster.Clear(&ctx.Partitions);

    state.Bindings.BeginPass();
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
    state.NoteGroups(world);
    state.NoteWhoTargetsSee(world);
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
    DecisionAllies& allies = world.GetResource<DecisionAllies>();
    allies.EndPass();
    state.Spent.AlliesLeftOut += allies.LeftOut();
    state.Bindings.EndPass();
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

DecisionOption DecisionAgents::OptionAt(const World& world, const DecisionProfile& profile, std::uint32_t option)
{
    const BoundDecisionProfile* runtime = Impl->Bindings.Bind(world, &profile);
    return runtime != nullptr && option < runtime->Options.size() ? ToldToGame(runtime->Options[option]) : DecisionOption{};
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
    const DecisionRecord* record = Impl->FindRecord(agent);
    return record != nullptr ? DescribeDecision(*record) : "no decision yet";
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
                       "waits for a place run, {:.2f} group counts and {:.2f} allies left out a tick",
                       spent.Seconds / ticks * 1000.0, spent.WorstSeconds * 1000.0, spent.Ticks,
                       static_cast<double>(spent.Decisions) / ticks, static_cast<double>(spent.PlaceWaits) / ticks,
                       static_cast<double>(spent.GroupCounts) / ticks, static_cast<double>(spent.AlliesLeftOut) / ticks);
}

void ComponentTraits<DecisionAgent>::OnRemove(const DecisionAgent&, World& world, EntityId entity)
{
    ReleaseClaim(world, entity);
}

bool HasArrived(const DecisionAgent& agent, const Vec3d& position, float within)
{
    return agent.HasDestination && NavPlanarDistance(agent.Destination, position) <= within;
}

void ForgetDecisionPlace(World& world, EntityId agent)
{
    DecisionAgent* decisions = world.IsRegistered<DecisionAgent>() ? world.TryGet<DecisionAgent>(agent) : nullptr;
    if (decisions == nullptr)
        return;
    ReleaseClaim(world, agent);
    const std::uint32_t option = decisions->Option;
    const AbilityId running = decisions->Running;
    const TacticClocks sinceTactics = decisions->SinceTactics;
    *decisions = DecisionAgent{};
    decisions->SinceTactics = sinceTactics;
    decisions->Option = option;
    decisions->Running = running;
}
