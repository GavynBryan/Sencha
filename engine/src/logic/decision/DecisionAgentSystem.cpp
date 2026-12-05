#include <logic/decision/DecisionAgentSystem.h>

#include <abilities/AbilityActivations.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityRequestQueue.h>
#include <app/GameContexts.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <core/logging/Logger.h>
#include <debug/DebugLines.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/Claims.h>
#include <navigation/NavAgent.h>
#include <navigation/NavTraversal.h>
#include <navigation/ZoneNavigation.h>
#include <perception/ObservationSharing.h>
#include <physics/MotionPrediction.h>
#include <physics/PhysicsQueries.h>
#include <spatial/candidates/CandidateEvaluation.h>
#include <spatial/candidates/CandidateEvaluationData.h>
#include <spatial/candidates/CandidateEvaluator.h>
#include <spatial/candidates/CandidateScratch.h>
#include <spatial/sight/SightComponents.h>
#include <world/RuntimeWorld.h>
#include <perception/PerceptionVocabulary.h>
#include <world/FocusPartitions.h>
#include <world/SimulationAuthority.h>
#include <zone/CrossesZones.h>
#include <zone/ZonePlacement.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>

namespace
{
    constexpr std::uint32_t kStaggerSlots = 8;
    // Within this of a step on the ground plane, the step counts as reached.
    constexpr float kArrivedMetres = 1.0f;
    // Within this of a visited place on the ground plane, it counts as reached.
    constexpr float kVisitedMetres = 2.5f;
    constexpr std::size_t kVisitedPlaces = 32;
    // The holder key an agent's one claim is held under.
    constexpr std::uint64_t kClaimKey = 1;
    // A place visited this long ago is worth visiting again.
    constexpr float kVisitedSeconds = 30.0f;
    // How far ahead a predicted target is placed.
    constexpr float kPredictedSeconds = 1.2f;
    // How long a lost contact is followed on along its last motion.
    constexpr float kMostContactSeconds = 2.0f;

    const Vec4 kDestinationColor{ 0.2f, 0.9f, 0.4f, 1.0f };
    const Vec4 kTargetColor{ 0.95f, 0.3f, 0.25f, 1.0f };
    const Vec4 kCandidateColor{ 0.35f, 0.6f, 0.95f, 1.0f };
    const Vec4 kRejectedColor{ 0.4f, 0.4f, 0.4f, 1.0f };

    enum class EntityRole : std::uint8_t
    {
        Self,
        Target,
        None,
    };

    struct OptionRuntime
    {
        const DecisionOptionPlan* Plan = nullptr;
        AbilityId Ability;
        GameplayTagId ClaimTag;
    };

    struct ProfileRuntime
    {
        const DecisionProfile* Profile = nullptr;
        std::optional<DataAssetLease<SelectionTableDesc>> TableLease;
        SelectionTableBinding Table;
        bool TableBound = false;
        bool Reported = false;
        GameplayTagId Hostile;
        std::vector<const DecisionInput*> Inputs;
        std::vector<EntityRole> Entities;
        std::vector<OptionRuntime> Options;
    };

    // A place evaluation the profile's options name, bound once however many name it.
    struct PlaceRuntime
    {
        std::string Path;
        std::optional<DataAssetLease<CandidateEvaluationDesc>> Lease;
        CandidateEvaluationBinding Binding;
        bool Bound = false;
    };

    // Places a group has visited and when, oldest overwritten first.
    struct VisitLog
    {
        GameplayTagId Group;
        std::vector<Vec3d> Places;
        std::vector<double> When;
        std::size_t Next = 0;
    };

    struct Due
    {
        EntityId Entity;
        DecisionAgent* Agent;
        const ObservationMemory* Memory;
        Vec3d Position;
    };

    // An agent the pass saw: whether it may decide this tick, and whether its clock says to.
    struct Seen
    {
        Due Agent;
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
    void Know(DecisionAgent& agent, const ObservationMemoryEntry& target, const World& world, EntityId self)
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
    bool PlaceStale(const ProfileRuntime& runtime, const DecisionAgent& agent, const ObservationMemoryEntry* target,
                    const Vec3d& position)
    {
        if (!agent.HasDestination || agent.PlaceOption >= runtime.Options.size()
            || runtime.Options[agent.PlaceOption].Plan == nullptr)
            return true;
        const DecisionOptionPlan& plan = *runtime.Options[agent.PlaceOption].Plan;
        return agent.DestinationSeconds > plan.PositionSeconds
            || (plan.ReplaceOnArrival && FlatDistance(agent.Destination, position) <= kArrivedMetres)
            || TargetMovedPast(plan, target, agent.DestinationTarget);
    }
}

struct DecisionAgents::State
{
    State(Services services, DecisionHooks hooks) : Use(std::move(services)), Hooks(std::move(hooks))
    {
        RegisterBuiltInSlots();
    }

    Services Use;
    DecisionHooks Hooks;
    std::unordered_map<std::string, DecisionInput> Inputs;
    std::vector<std::pair<std::string, DecisionSlot>> Slots;
    std::vector<PlaceRuntime> PlaceRuntimes;
    // Sized for the largest place run content asks for: a search floods far.
    CandidateScratch Places{ CandidateLimits{ .MaxCandidates = 256, .MaxCriteria = 16, .MaxReachableRegions = 4096 } };
    CandidateResultBuffer Results{ 4 };
    std::array<CandidateSlotBinding, 16> Bindings{};
    std::array<GameplayTagId, kNavMaxTraversalKinds> Capabilities{};
    std::array<CandidatePoint, 1> TargetPoint{};
    std::array<CandidatePoint, 1> TargetPositionPoint{};
    std::array<CandidatePoint, 1> CurrentPoint{};
    std::array<CandidatePoint, 1> ContactPoint{};
    std::array<CandidatePoint, 1> SelfPoint{};
    std::array<CandidatePoint, 1> PredictedPoint{};
    std::vector<CandidatePoint> VisitedPoints;
    bool Drawing = false;
    const World* QueriedWorld = nullptr;
    std::optional<Query<Write<DecisionAgent>, Read<ObservationMemory>, Read<WorldTransform>>> Agents;
    std::vector<std::unique_ptr<ProfileRuntime>> Profiles;
    std::vector<DecisionRecord> Records;
    std::vector<VisitLog> Visits;
    SelectionScratch Selection;
    std::vector<float> InputValues;
    std::vector<EntityId> EntityValues;
    std::vector<std::string> Errors;
    std::vector<Seen> SeenNow;
    // Oldest first: the order place runs go to agents that found the budget spent.
    std::vector<PlaceWaiter> Waiters;
    std::vector<const DecisionProfile*> BlindProfiles;
    GameplayTagId Group;
    double Now = 0.0;
    std::uint32_t RunsThisTick = 0;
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

    [[nodiscard]] const ProfileRuntime* Resolved(const DecisionProfile* profile) const
    {
        const auto found = std::ranges::find(Profiles, profile, [](const auto& runtime) { return runtime->Profile; });
        return found != Profiles.end() ? found->get() : nullptr;
    }

    ProfileRuntime* RuntimeFor(const World& world, const DecisionProfile* profile)
    {
        if (profile == nullptr)
            return nullptr;
        auto found = std::ranges::find(Profiles, profile, [](const auto& runtime) { return runtime->Profile; });
        if (found == Profiles.end())
        {
            auto runtime = std::make_unique<ProfileRuntime>();
            runtime->Profile = profile;
            runtime->TableLease.emplace(profile->Table, kSelectionTableTypeName);
            if (const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
                runtime->Hostile = tags->FindTag(profile->Hostile);
            Profiles.push_back(std::move(runtime));
            found = Profiles.end() - 1;
        }
        return Bind(world, **found) ? found->get() : nullptr;
    }

    bool Bind(const World& world, ProfileRuntime& runtime)
    {
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        const AuthoredQueryRegistry* queries = Use.Queries != nullptr ? &Use.Queries->Registry() : nullptr;
        Errors.clear();
        bool rebound = false;
        if (!runtime.TableBound)
        {
            if (runtime.TableLease->Get(Use.Assets->Assets, Use.Assets->DataAssets) == nullptr)
                return false;
            runtime.TableBound = runtime.Table.BindFrom(Use.Assets->DataAssets, runtime.TableLease->Handle(), queries,
                                                        tags, Errors);
            rebound = true;
        }
        else
        {
            rebound = runtime.Table.Refresh(Use.Assets->DataAssets, queries, tags, Errors);
        }
        const SelectionTable* table = runtime.Table.Table();
        if (table == nullptr)
        {
            Report(runtime, "its table did not bind");
            return false;
        }
        if (rebound)
            Map(runtime, *table);
        return true;
    }

    void Map(ProfileRuntime& runtime, const SelectionTable& table)
    {
        runtime.Inputs.clear();
        for (const std::string& name : table.Inputs())
        {
            const auto found = Inputs.find(name);
            runtime.Inputs.push_back(found != Inputs.end() ? &found->second : nullptr);
            if (found == Inputs.end() && Use.Log != nullptr)
                Use.Log->Error("Decision table '{}' reads input '{}', which the game does not supply", table.Name(), name);
        }
        runtime.Entities.clear();
        for (const std::string& name : table.Entities())
            runtime.Entities.push_back(name == "querier" ? EntityRole::Self
                                       : name == "target"  ? EntityRole::Target
                                                           : EntityRole::None);
        runtime.Options.clear();
        for (const SelectionOption& option : table.Options())
        {
            OptionRuntime& out = runtime.Options.emplace_back();
            out.Plan = runtime.Profile->PlanFor(option.Name);
            if (out.Plan == nullptr && Use.Log != nullptr)
                Use.Log->Error("Decision table '{}' option '{}' has no plan in its profile", table.Name(), option.Name);
        }
        for (const DecisionOptionPlan& plan : runtime.Profile->Options)
            if (!plan.Position.empty() && PlaceFor(plan.Position) == nullptr)
                PlaceRuntimes.push_back(PlaceRuntime{ .Path = plan.Position,
                                                      .Lease = DataAssetLease<CandidateEvaluationDesc>(
                                                          plan.Position, kCandidateEvaluationTypeName),
                                                      .Binding = {},
                                                      .Bound = false });
        if (Hooks.Bound)
            Hooks.Bound(*runtime.Profile);
    }

    PlaceRuntime* PlaceFor(const std::string& path)
    {
        const auto found = std::ranges::find(PlaceRuntimes, path, &PlaceRuntime::Path);
        return found != PlaceRuntimes.end() ? &*found : nullptr;
    }

    const CandidateEvaluation* BindPlace(const World& world, PlaceRuntime& place)
    {
        const CandidateBindEnvironment environment{ world.TryGetResource<GameplayTagRegistry>(),
                                                    Use.Queries != nullptr ? &Use.Queries->Registry() : nullptr };
        Errors.clear();
        if (!place.Bound)
        {
            if (place.Lease->Get(Use.Assets->Assets, Use.Assets->DataAssets) == nullptr)
                return nullptr;
            place.Bound = place.Binding.BindFrom(Use.Assets->DataAssets, place.Lease->Handle(),
                                                 Use.Assets->CandidateOperations, environment, Errors);
            if (!place.Bound && Use.Log != nullptr)
                Use.Log->Error("Decision position '{}' did not bind", place.Path);
        }
        else
        {
            (void)place.Binding.Refresh(Use.Assets->DataAssets, Use.Assets->CandidateOperations, environment, Errors);
        }
        return place.Binding.Evaluation();
    }

    using Points = std::optional<std::span<const CandidatePoint>>;

    void RegisterBuiltInSlots()
    {
        Slots.emplace_back("target", [this](const DecisionSlotQuery& q) { return TargetSlot(q); });
        Slots.emplace_back("target_position", [this](const DecisionSlotQuery& q) -> Points {
            if (q.Target == nullptr && !q.Agent.Engaged)
                return std::nullopt;
            TargetPositionPoint[0] = CandidatePoint{ .Position = q.Known };
            return TargetPositionPoint;
        });
        Slots.emplace_back("current", [this](const DecisionSlotQuery& q) -> Points {
            if (!q.Agent.HasDestination)
                return std::nullopt;
            CurrentPoint[0] = CandidatePoint{ .Position = q.Agent.Destination };
            return CurrentPoint;
        });
        Slots.emplace_back("contact", [this](const DecisionSlotQuery& q) { return ContactSlot(q); });
        Slots.emplace_back("self", [this](const DecisionSlotQuery& q) -> Points {
            const WorldTransform* pose = q.Entities.TryGet<WorldTransform>(q.Self);
            SelfPoint[0] = pose != nullptr ? CandidatePoint{ .Position = pose->Value.Position } : CandidatePoint{};
            return SelfPoint;
        });
        Slots.emplace_back("predicted", [this](const DecisionSlotQuery& q) { return PredictedSlot(q); });
        Slots.emplace_back("visited", [this](const DecisionSlotQuery&) { return VisitedSlot(); });
    }

    // Seen now, the target is read where it stands; otherwise it is where it
    // was known to be, facing the way it faced then.
    Points TargetSlot(const DecisionSlotQuery& q)
    {
        if (q.Target == nullptr && !q.Agent.Engaged)
            return std::nullopt;
        TargetPoint[0] = q.Target != nullptr && Sees(q.Entities, q.Self, q.Target->Subject)
            ? CandidatePoint{ .Entity = q.Target->Subject }
            : CandidatePoint{ .Position = q.Known, .Forward = q.Facing };
        return TargetPoint;
    }

    // Where a lost contact would be had it kept going, for a while.
    Points ContactSlot(const DecisionSlotQuery& q)
    {
        if (!q.Agent.Engaged)
            return std::nullopt;
        const float ahead = std::min(q.Agent.SecondsSinceContact, kMostContactSeconds);
        const float speed = q.Agent.ContactVelocity.Magnitude();
        ContactPoint[0] = CandidatePoint{ .Position = q.Agent.ContactPosition + q.Agent.ContactVelocity * ahead,
                                          .Forward = speed > 0.1f ? q.Agent.ContactVelocity / speed : Vec3d::Zero() };
        return ContactPoint;
    }

    Points PredictedSlot(const DecisionSlotQuery& q)
    {
        if (!q.Agent.Engaged)
            return std::nullopt;
        PredictedPoint[0] = CandidatePoint{
            .Position = Use.Physics != nullptr
                ? PredictMotion(PhysicsQueries(*Use.Physics), q.Known, q.Agent.ContactVelocity, kPredictedSeconds,
                                q.Agent.Target)
                : q.Known + q.Agent.ContactVelocity * kPredictedSeconds };
        return PredictedPoint;
    }

    Points VisitedSlot()
    {
        VisitedPoints.clear();
        const auto found = std::ranges::find(Visits, Group, &VisitLog::Group);
        if (Group.IsValid() && found != Visits.end())
            for (std::size_t index = 0; index < found->Places.size(); ++index)
                if (Now - found->When[index] < kVisitedSeconds)
                    VisitedPoints.push_back(CandidatePoint{ .Position = found->Places[index] });
        return VisitedPoints;
    }

    std::size_t BindSlots(const CandidateEvaluation& evaluation, const DecisionSlotQuery& query)
    {
        std::size_t bound = 0;
        for (const auto& [name, slot] : Slots)
        {
            const std::optional<std::uint8_t> index = evaluation.FindSlot(name);
            if (!index || bound >= Bindings.size())
                continue;
            if (const Points points = slot(query))
                Bindings[bound++] = CandidateSlotBinding{ *index, *points };
        }
        return bound;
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
                                  std::size_t bound, const std::optional<Vec3d>& about)
    {
        CandidateContext context;
        context.Querier = self;
        context.Slots = std::span(Bindings.data(), bound);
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
        bool Ran = false;
    };

    // Where the option goes; Ran says whether an evaluation ran, which spends the tick's budget.
    PlaceChoice ChoosePlace(World& world, EntityId self, const DecisionAgent& agent, const DecisionOptionPlan& plan,
                            const ObservationMemoryEntry* target, std::uint64_t tick, DecisionRecord& record)
    {
        CandidateEvaluator* candidates = Use.Candidates ? Use.Candidates() : nullptr;
        PlaceRuntime* place = PlaceFor(plan.Position);
        const CandidateEvaluation* evaluation = candidates != nullptr && place != nullptr ? BindPlace(world, *place) : nullptr;
        if (evaluation == nullptr)
            return {};
        const DecisionSlotQuery query{ world, self, agent, target,
                                       target != nullptr ? target->Position : agent.ContactPosition,
                                       target != nullptr ? target->Facing : agent.ContactFacing };
        const std::size_t bound = BindSlots(*evaluation, query);

        const CandidateTraceLevel level = Drawing ? CandidateTraceLevel::Full : CandidateTraceLevel::Summary;
        if (!record.Places || record.Places->Level() != level)
            record.Places.emplace(level, Drawing ? 128u : 0u);
        const std::optional<Vec3d> about = target != nullptr || agent.Engaged ? std::optional(query.Known) : std::nullopt;
        const CandidateRunResult result = candidates->Evaluate(
            *evaluation, PlaceContext(world, self, agent, tick, bound, about), Places, Results, &*record.Places);
        if (result.Status != CandidateRunStatus::Success || Results.Entries().empty())
            return { .Place = std::nullopt, .Ran = true };
        const CandidateResultEntry& best = Results.Entries().front();
        return { .Place = DecisionPlace{ .Position = best.Position, .Score = best.Score }, .Ran = true };
    }

    void Report(ProfileRuntime& runtime, std::string_view what)
    {
        if (runtime.Reported || Use.Log == nullptr)
            return;
        runtime.Reported = true;
        std::string detail;
        for (const std::string& error : Errors)
            detail += "; " + error;
        Use.Log->Error("Decision profile for table '{}': {}{}", runtime.Profile->Table, what, detail);
    }

    const ObservationMemoryEntry* ChooseTarget(const World& world, const ProfileRuntime& runtime,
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

    AbilityId AbilityOf(const World& world, OptionRuntime& option) const
    {
        if (!option.Ability.IsValid() && option.Plan != nullptr)
            if (const AbilityRegistry* abilities = world.TryGetResource<AbilityRegistry>())
                option.Ability = abilities->Find(option.Plan->Ability);
        return option.Ability;
    }

    GameplayTagId ClaimTagOf(const World& world, OptionRuntime& option) const
    {
        if (!option.ClaimTag.IsValid() && option.Plan != nullptr && !option.Plan->Claim.empty())
            if (const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
                option.ClaimTag = tags->FindTag(option.Plan->Claim);
        return option.ClaimTag;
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
        return ClaimCapacity(plan.ClaimCount, plan.ClaimShare, GroupSize(world));
    }

    void ReleaseClaim(World& world, EntityId self, DecisionAgent& agent)
    {
        if (agent.ClaimOption == kNoDecisionOption)
            return;
        if (ClaimBoard* board = world.TryGetResource<ClaimBoard>())
            board->ReleaseAll(LeaseOwner{ self, kClaimKey });
        agent.ClaimOption = kNoDecisionOption;
    }

    // An option with no plan or ability, or whose claim others have filled, is ruled out.
    std::uint64_t Unavailable(World& world, EntityId self, ProfileRuntime& runtime, const DecisionAgent& agent)
    {
        std::uint64_t unavailable = agent.Unavailable;
        const ClaimBoard* board = world.TryGetResource<ClaimBoard>();
        for (std::uint32_t index = 0; index < runtime.Options.size(); ++index)
        {
            OptionRuntime& candidate = runtime.Options[index];
            if (candidate.Plan == nullptr || !AbilityOf(world, candidate).IsValid())
            {
                unavailable |= Bit(index);
                continue;
            }
            const GameplayTagId claim = ClaimTagOf(world, candidate);
            if (claim.IsValid() && Group.IsValid() && board != nullptr && !board->Holds(world, Group, claim, self)
                && board->Count(world, Group, claim) >= ClaimCapacityFor(world, *candidate.Plan))
                unavailable |= Bit(index);
        }
        return unavailable;
    }

    void Gather(const ProfileRuntime& runtime, const DecisionMoment& moment)
    {
        InputValues.clear();
        for (const DecisionInput* read : runtime.Inputs)
            InputValues.push_back(read != nullptr ? (*read)(moment) : 0.0f);
        EntityValues.clear();
        for (const EntityRole role : runtime.Entities)
            EntityValues.push_back(role == EntityRole::Self     ? moment.Self
                                   : role == EntityRole::Target ? moment.Agent.Target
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

    void Track(World& world, EntityId self, DecisionAgent& agent, const ProfileRuntime& runtime,
               const ObservationMemoryEntry* target, const Vec3d& position)
    {
        if (target != nullptr && !agent.Engaged && Hooks.TargetFound)
            Hooks.TargetFound(world, self);
        agent.Target = target != nullptr ? target->Subject : EntityId{};
        if (target != nullptr)
            Know(agent, *target, world, self);
        Group = GroupOf(world, self);
        if (Hooks.Prepare)
            Hooks.Prepare(world, self, agent, target, position);
        const SelectionTable& table = *runtime.Table.Table();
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
    bool TakeClaim(World& world, EntityId self, DecisionAgent& agent, OptionRuntime& option, std::uint32_t index)
    {
        if (agent.ClaimOption == index)
            return true;
        ReleaseClaim(world, self, agent);
        const GameplayTagId claim = ClaimTagOf(world, option);
        ClaimBoard* claims = world.TryGetResource<ClaimBoard>();
        if (!claim.IsValid() || !Group.IsValid() || claims == nullptr)
            return true;
        if (!claims->Take(world, Group, claim, LeaseOwner{ self, kClaimKey }, ClaimCapacityFor(world, *option.Plan)))
            return false;
        agent.ClaimOption = index;
        return true;
    }

    void RecordVisited(const Vec3d& place)
    {
        if (!Group.IsValid())
            return;
        auto found = std::ranges::find(Visits, Group, &VisitLog::Group);
        if (found == Visits.end())
            found = Visits.insert(Visits.end(), VisitLog{ .Group = Group, .Places = {}, .When = {}, .Next = 0 });
        if (found->Places.size() < kVisitedPlaces)
        {
            found->Places.push_back(place);
            found->When.push_back(Now);
        }
        else
        {
            found->Places[found->Next] = place;
            found->When[found->Next] = Now;
        }
        found->Next = (found->Next + 1) % kVisitedPlaces;
    }

    // False when the option must wait: for the tick's budget, or for somewhere to go.
    bool Place(World& world, EntityId self, DecisionAgent& agent, const ProfileRuntime& runtime, std::uint32_t index,
               const ObservationMemoryEntry* target, const Vec3d& position, std::uint64_t tick, std::uint32_t budget,
               DecisionRecord& record)
    {
        const SelectionTable& table = *runtime.Table.Table();
        const DecisionOptionPlan& plan = *runtime.Options[index].Plan;
        if (RunsThisTick >= budget)
        {
            ++Spent.PlaceWaits;
            Waiters.push_back({ .Entity = self, .Option = index, .Target = target != nullptr ? target->Subject : EntityId{},
                                .TargetAt = target != nullptr ? target->Position : agent.ContactPosition });
            record.Note = "waiting for a position run";
            return false;
        }
        if (agent.HasDestination && agent.PlaceOption < runtime.Options.size()
            && runtime.Options[agent.PlaceOption].Plan != nullptr && runtime.Options[agent.PlaceOption].Plan->MarksVisited
            && FlatDistance(agent.Destination, position) <= kVisitedMetres)
            RecordVisited(agent.Destination);
        const PlaceChoice choice = ChoosePlace(world, self, agent, plan, target, tick, record);
        RunsThisTick += choice.Ran ? 1u : 0u;
        if (!choice.Place)
        {
            record.Nowhere = record.Places;
            agent.Unavailable |= Bit(index);
            agent.UnavailableSeconds = runtime.Profile->UnavailableSeconds;
            agent.UntilDecision = 0.0f;
            record.Note = std::format("{} found nowhere to go", table.Options()[index].Name);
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

    void Execute(World& world, EntityId self, DecisionAgent& agent, const OptionRuntime& option, std::uint32_t index,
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

    void Act(World& world, EntityId self, DecisionAgent& agent, ProfileRuntime& runtime, std::uint32_t index,
             const ObservationMemoryEntry* target, const Vec3d& position, std::uint64_t tick, std::uint32_t budget,
             DecisionRecord& record)
    {
        const std::string& name = runtime.Table.Table()->Options()[index].Name;
        OptionRuntime& option = runtime.Options[index];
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

    void Decide(World& world, const Due& due, std::uint64_t tick, std::uint32_t budget)
    {
        const EntityId self = due.Entity;
        DecisionAgent& agent = *due.Agent;
        ProfileRuntime* runtime = RuntimeFor(world, Hooks.ProfileOf ? Hooks.ProfileOf(world, self) : nullptr);
        if (runtime == nullptr)
            return;
        const SelectionTable& table = *runtime->Table.Table();
        DecisionRecord& record = RecordFor(self);
        record.Table = std::string(table.Name());
        if (agent.Decisions == 0)
            WarnIfBlindToHostile(world, self, *runtime);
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
            LeaveTheLine(self);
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
    std::optional<Seen> Advance(World& world, const Due& seen, float elapsed, bool frozen)
    {
        const EntityId entity = seen.Entity;
        DecisionAgent& agent = *seen.Agent;
        const ObservationMemory& memory = *seen.Memory;
        if (!agent.Started)
        {
            agent.Started = true;
            agent.UntilDecision = static_cast<float>(entity.Index % kStaggerSlots) / kStaggerSlots * 0.25f;
        }
        const DecisionTurn turn = Hooks.Turn ? Hooks.Turn(world, entity, elapsed) : DecisionTurn::Decide;
        if (turn == DecisionTurn::Skip)
            return std::nullopt;
        Tick(agent, elapsed);
        if (const ObservationMemoryEntry* known = FindRemembered(memory, agent.Target))
            Know(agent, *known, world, entity);
        const ProfileRuntime* resolved = Hooks.ProfileOf ? Resolved(Hooks.ProfileOf(world, entity)) : nullptr;
        const DecisionOptionPlan* underway =
            resolved != nullptr && agent.Option < resolved->Options.size() ? resolved->Options[agent.Option].Plan : nullptr;
        const bool committed = underway != nullptr && underway->Commits && IsAbilityLive(world, entity, agent.Running);
        const bool mayDecide = !frozen && turn == DecisionTurn::Decide && !committed;
        return Seen{ .Agent = seen, .MayDecide = mayDecide, .Ready = mayDecide && agent.UntilDecision <= 0.0f };
    }

    [[nodiscard]] bool WaitsFor(EntityId entity, std::uint32_t option) const
    {
        return std::ranges::any_of(Waiters, [&](const PlaceWaiter& waiter) {
            return waiter.Entity == entity && waiter.Option == option;
        });
    }

    void LeaveTheLine(EntityId entity)
    {
        std::erase_if(Waiters, [&](const PlaceWaiter& waiter) { return waiter.Entity == entity; });
    }

    // A profile whose hostile tag its sight sensor does not look for never sees
    // a target: one warning per profile, at an agent's first decision.
    void WarnIfBlindToHostile(const World& world, EntityId agent, const ProfileRuntime& runtime)
    {
        const SightSensor* sight = world.IsRegistered<SightSensor>() ? world.TryGet<SightSensor>(agent) : nullptr;
        const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
        if (sight == nullptr || tags == nullptr || !sight->LooksFor.IsValid() || !runtime.Hostile.IsValid()
            || tags->IsDescendantOf(runtime.Hostile, sight->LooksFor) || tags->IsDescendantOf(sight->LooksFor, runtime.Hostile)
            || std::ranges::find(BlindProfiles, runtime.Profile) != BlindProfiles.end())
            return;
        BlindProfiles.push_back(runtime.Profile);
        if (Use.Log != nullptr)
            Use.Log->Warn("Decision profile for table '{}' is hostile to {}, but the sight sensor of its agent looks only "
                          "for {}, so it never sees a target",
                          runtime.Profile->Table, tags->GetName(runtime.Hostile), tags->GetName(sight->LooksFor));
    }

    Seen* FindSeen(EntityId entity)
    {
        const auto found = std::ranges::lower_bound(SeenNow, entity, {}, [](const Seen& seen) { return seen.Agent.Entity; });
        return found != SeenNow.end() && found->Agent.Entity == entity ? &*found : nullptr;
    }

    // A waiter's choice no longer stands once its option is ruled out, it would
    // choose another target, or its target has moved as far as would make a
    // chosen place stale.
    bool ChoiceStands(const World& world, const PlaceWaiter& waiter, const Seen& seen) const
    {
        const ProfileRuntime* runtime = Hooks.ProfileOf ? Resolved(Hooks.ProfileOf(world, waiter.Entity)) : nullptr;
        if (runtime == nullptr || waiter.Option >= runtime->Options.size() || runtime->Options[waiter.Option].Plan == nullptr
            || (seen.Agent.Agent->Unavailable & Bit(waiter.Option)) != 0)
            return false;
        const ObservationMemoryEntry* target = ChooseTarget(world, *runtime, *seen.Agent.Memory, seen.Agent.Position);
        const EntityId chosen = target != nullptr ? target->Subject : EntityId{};
        return chosen == waiter.Target && !TargetMovedPast(*runtime->Options[waiter.Option].Plan, target, waiter.TargetAt);
    }

    // Drops waiters the pass did not see or whose choice no longer stands; those
    // decide afresh this tick. The rest still decide on their own clocks, and
    // keep their turn while they choose the same option.
    void SettleWaiters(const World& world)
    {
        std::erase_if(Waiters, [&](const PlaceWaiter& waiter) {
            Seen* seen = FindSeen(waiter.Entity);
            if (seen == nullptr)
                return true;
            if (!ChoiceStands(world, waiter, *seen))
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
            for (std::size_t index = 0; index < Waiters.size() && RunsThisTick < budget;)
            {
                Seen& seen = *FindSeen(Waiters[index].Entity);
                const bool inFocus =
                    focus != nullptr && focus->Partitions.Contains(world.GetEntityPartition(seen.Agent.Entity));
                if (!seen.MayDecide || inFocus != focused)
                {
                    ++index;
                    continue;
                }
                Waiters.erase(Waiters.begin() + static_cast<std::ptrdiff_t>(index));
                seen.Ready = false;
                DecisionAgent& agent = *seen.Agent.Agent;
                if (const DecisionProfile* profile = Hooks.ProfileOf ? Hooks.ProfileOf(world, seen.Agent.Entity) : nullptr)
                    agent.UntilDecision = std::max(agent.UntilDecision, 0.0f) + profile->DecisionSeconds;
                Decide(world, seen.Agent, ctx.Time.TickIndex, budget);
            }
    }

    void Draw(World& world, const DecisionRunSettings& settings)
    {
        if (!world.HasResource<DebugLineChannels>())
            world.AddResource<DebugLineChannels>();
        DebugLineChannels& channels = world.GetResource<DebugLineChannels>();
        DebugLineList& lines = channels.Lines(channels.Channel(settings.DebugChannel));
        lines.Clear();
        if (!settings.Drawing)
            return;
        std::as_const(world).ForEachComponent<DecisionAgent>([&](EntityId entity, const DecisionAgent& agent) {
            const WorldTransform* pose = world.TryGet<WorldTransform>(entity);
            if (pose != nullptr && agent.HasDestination)
            {
                lines.AddOnTop(pose->Value.Position, agent.Destination, kDestinationColor);
                AppendMarker(lines, agent.Destination, 0.4f, kDestinationColor);
            }
            const ObservationMemory* memory = world.TryGet<ObservationMemory>(entity);
            if (const ObservationMemoryEntry* target = memory != nullptr ? FindRemembered(*memory, agent.Target) : nullptr)
            {
                AppendMarker(lines, target->Position, 0.3f, kTargetColor);
                lines.AddOnTop(target->Position, target->Position + target->Velocity * 0.5f, kTargetColor);
            }
        });
        for (const DecisionRecord& record : Records)
        {
            if (!record.Places)
                continue;
            for (const CandidateTraceRow& row : record.Places->Rows())
            {
                const bool rejected = row.Outcome == CandidateTraceOutcome::Rejected;
                const Vec3d top = row.Position + Vec3d(0.0f, rejected ? 0.2f : 0.2f + row.Score, 0.0f);
                lines.AddTested(row.Position, top, rejected ? kRejectedColor : kCandidateColor);
            }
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
    Impl->Inputs.insert_or_assign(std::move(name), std::move(input));
}

void DecisionAgents::RegisterSlot(std::string name, DecisionSlot slot)
{
    const auto found = std::ranges::find(Impl->Slots, name, &std::pair<std::string, DecisionSlot>::first);
    if (found != Impl->Slots.end())
        found->second = std::move(slot);
    else
        Impl->Slots.emplace_back(std::move(name), std::move(slot));
}

void DecisionAgents::Close()
{
    Impl->Profiles.clear();
    Impl->Records.clear();
    Impl->PlaceRuntimes.clear();
}

void DecisionAgents::Run(FixedLogicContext& ctx, const DecisionRunSettings& settings)
{
    World& world = ctx.Entities;
    State& state = *Impl;
    if (!world.IsRegistered<DecisionAgent>() || !world.IsRegistered<ObservationMemory>() || !IsSimulationAuthority(world)
        || state.Use.Assets == nullptr)
        return;
    if (state.QueriedWorld != &world)
    {
        state.Agents.emplace(world);
        state.QueriedWorld = &world;
    }
    const auto started = std::chrono::steady_clock::now();
    const float elapsed = static_cast<float>(ctx.Time.DeltaSeconds);
    state.Now += elapsed;
    state.RunsThisTick = 0;
    state.Drawing = settings.Drawing;
    state.Roster.Clear(&ctx.Partitions);

    state.SeenNow.clear();
    state.Agents->ForEachChunkIn(ctx.Partitions, [&](auto& view) {
        auto agents = view.template Write<DecisionAgent>();
        const auto memories = view.template Read<ObservationMemory>();
        const auto transforms = view.template Read<WorldTransform>();
        for (std::uint32_t row = 0; row < view.Count(); ++row)
            if (const std::optional<Seen> seen = state.Advance(
                    world, Due{ view.Entity(row), &agents[row], &memories[row], transforms[row].Value.Position }, elapsed,
                    settings.Frozen))
                state.SeenNow.push_back(*seen);
    });
    std::ranges::sort(state.SeenNow, {}, [](const Seen& seen) { return seen.Agent.Entity; });
    state.SettleWaiters(world);
    state.ServeWaiters(world, ctx, settings.PlaceRuns);
    for (const Seen& seen : state.SeenNow)
    {
        if (!seen.Ready)
            continue;
        const Due& due = seen.Agent;
        if (const DecisionProfile* profile = state.Hooks.ProfileOf ? state.Hooks.ProfileOf(world, due.Entity) : nullptr)
            due.Agent->UntilDecision = std::max(due.Agent->UntilDecision + profile->DecisionSeconds, 0.0f);
        state.Decide(world, due, ctx.Time.TickIndex, settings.PlaceRuns);
    }
    state.Spent.Waiting = static_cast<std::uint32_t>(state.Waiters.size());
    std::erase_if(state.Records, [&](const DecisionRecord& record) { return !world.IsAlive(record.Agent); });

    if (settings.Drawing || state.WasDrawing)
        state.Draw(world, settings);
    state.WasDrawing = settings.Drawing;

    const double cost = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    ++state.Spent.Ticks;
    state.Spent.Seconds += cost;
    state.Spent.WorstSeconds = std::max(state.Spent.WorstSeconds, cost);
}

bool DecisionAgents::HasBound(const DecisionProfile& profile) const
{
    return Impl->Resolved(&profile) != nullptr;
}

std::string_view DecisionAgents::OptionName(const World& world, const DecisionProfile& profile, std::uint32_t option)
{
    const ProfileRuntime* runtime = Impl->RuntimeFor(world, &profile);
    const SelectionTable* table = runtime != nullptr ? runtime->Table.Table() : nullptr;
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
    if (found == Impl->Records.end())
        return "no decision yet";
    std::string text = std::format("table '{}': {}\n", found->Table, found->Note);
    text += DescribeSelectionTrace(found->Trace);
    if (found->Places)
        text += DescribeCandidateTrace(*found->Places);
    if (found->Nowhere)
        text += "  last run that found nowhere:\n" + DescribeCandidateTrace(*found->Nowhere);
    return text;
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
