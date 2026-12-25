#include "DecisionBindings.h"

#include <abilities/AbilityGrants.h>
#include <abilities/AbilityRegistry.h>
#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <core/logging/Logger.h>
#include <core/text/JoinText.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <spatial/candidates/CandidateEvaluationData.h>
#include <spatial/candidates/CandidateEvaluator.h>
#include <spatial/candidates/CandidateScratch.h>
#include <spatial/sight/SightComponents.h>

#include <algorithm>
#include <format>
#include <set>
#include <span>
#include <utility>

namespace
{
    // "'asset://place.sdata' (least_turn 90)": two options may use one place with different values.
    std::string PlaceName(std::string_view path, std::span<const AuthoredParameterValue> given)
    {
        std::vector<std::string> values;
        for (const AuthoredParameterValue& value : given)
            values.push_back(value.Value ? std::format("{} {}", value.Key, *value.Value)
                                         : std::format("{} '{}'", value.Key, value.Text.value_or("")));
        return values.empty() ? std::format("'{}'", path) : std::format("'{}' ({})", path, JoinText(values, ", "));
    }
}

std::string DecisionProfileText(const DecisionProfile& profile)
{
    return profile.Name.empty() ? std::format("Decision profile for table '{}'", profile.Table)
                                : std::format("Decision profile '{}'", profile.Name);
}

DecisionBindings::DecisionBindings(const DecisionAgents::Services& services, const DecisionHooks& hooks,
                                   const CandidateScratch& places)
    : Use(services)
    , Hooks(hooks)
    , PlaceScratch(places)
{
}

void DecisionBindings::BeginPass()
{
    Matches.clear();
    InPass = true;
}

void DecisionBindings::EndPass()
{
    Matches.clear();
    InPass = false;
}

DecisionBindings::MatchedProfile* DecisionBindings::Match(const DecisionProfile& profile)
{
    if (!InPass)
        Matches.clear();
    const auto matched = std::ranges::find(Matches, &profile, &MatchedProfile::Profile);
    if (matched != Matches.end())
        return &*matched;
    const auto found = std::ranges::find_if(Profiles, [&](const auto& bound) { return bound->Profile == profile; });
    return found != Profiles.end() ? &Matches.emplace_back(&profile, found->get()) : nullptr;
}

BoundDecisionProfile* DecisionBindings::Find(const DecisionProfile* profile)
{
    const MatchedProfile* matched = profile != nullptr ? Match(*profile) : nullptr;
    return matched != nullptr ? matched->Bound : nullptr;
}

BoundDecisionProfile* DecisionBindings::Bind(const World& world, const DecisionProfile* profile)
{
    if (profile == nullptr)
        return nullptr;
    MatchedProfile* matched = Match(*profile);
    if (matched == nullptr)
    {
        BoundDecisionProfile& bound = *Profiles.emplace_back(std::make_unique<BoundDecisionProfile>());
        bound.Profile = *profile;
        if (bound.NamesTable())
            bound.Table = { profile->Table, kSelectionTableTypeName };
        else
            bound.Tactics = TacticTable(*profile);
        matched = &Matches.emplace_back(profile, &bound);
    }
    BoundDecisionProfile& bound = *matched->Bound;
    if (!std::exchange(matched->Refreshed, true))
        Refresh(world, bound);
    return bound.BoundTable() != nullptr ? &bound : nullptr;
}

void DecisionBindings::Refresh(const World& world, BoundDecisionProfile& bound)
{
    Errors.clear();
    const AuthoredQueryRegistry* queries = Use.Queries != nullptr ? &Use.Queries->Registry() : nullptr;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const LeasedBindingStep step = bound.NamesTable()
        ? bound.Table.Update(*Use.Assets, Errors, queries, tags)
        : bound.Tactics.Update(*Use.Assets, queries, tags, Errors);
    if (step != LeasedBindingStep::Rebound)
        return;
    ++bound.Revision;
    if (const SelectionTable* table = bound.BoundTable())
        Resolve(world, bound, *table);
    else
        Report(std::format("{} did not bind: {}", DecisionProfileText(bound.Profile), JoinText(Errors, "; ")));
}

void DecisionBindings::Resolve(const World& world, BoundDecisionProfile& bound, const SelectionTable& table)
{
    const DecisionProfile& profile = bound.Profile;
    ResolveEntities(bound, table);
    bound.Hostile = ResolveTag(world, profile, "is hostile to", profile.Hostile);
    bound.Options.clear();
    if (bound.NamesTable())
        ResolvePlans(world, bound, table);
    else
        ResolveTactics(world, bound, table);
    for (const BoundDecisionOption& option : bound.Options)
        if (option.Action)
            AddPlace(*option.Action);
    ReportStateProblems(bound, table);
    ReportTagsPastTheMost(bound);
    if (Hooks.Bound)
        Hooks.Bound(profile);
}

void DecisionBindings::ResolveTactics(const World& world, BoundDecisionProfile& bound, const SelectionTable& table) const
{
    bound.Graph = bound.Tactics.StateGraph();
    FindStateTimeQuestions(bound.Graph, table);
    for (std::size_t index = 0; index < bound.Graph.Tactics.size(); ++index)
    {
        BoundDecisionOption& option = bound.Options.emplace_back(
            ResolveOption(world, bound.Profile, bound.Graph.TacticNames[index], &bound.Tactics.ActionOf(index)));
        option.Name = bound.Graph.Tactics[index].Name;
    }
}

void DecisionBindings::ResolvePlans(const World& world, BoundDecisionProfile& bound, const SelectionTable& table) const
{
    bound.Graph = MakeDecisionStateGraph(table);
    for (const SelectionOption& option : table.Options())
    {
        const DecisionOptionPlan* plan = bound.Profile.PlanFor(option.Name);
        bound.Options.push_back(ResolveOption(world, bound.Profile, option.Name, plan != nullptr ? &plan->Action : nullptr));
    }
    ReportUnusedPlans(bound.Profile, table);
}

void DecisionBindings::ReportStateProblems(const BoundDecisionProfile& bound, const SelectionTable& table) const
{
    if (Use.Log == nullptr || bound.NamesTable())
        return;
    const AuthoredQueryRegistry* queries = Use.Queries != nullptr ? &Use.Queries->Registry() : nullptr;
    for (const std::string& problem :
         FindDecisionStateProblems(bound.Graph, table, queries, bound.Profile.DecisionSeconds))
        Use.Log->Warn("{}: {}", DecisionProfileText(bound.Profile), problem);
}

void DecisionBindings::ReportTagsPastTheMost(const BoundDecisionProfile& bound) const
{
    std::set<GameplayTagId> carried;
    for (const BoundDecisionOption& option : bound.Options)
        carried.insert(option.Tags.begin(), option.Tags.end());
    if (carried.size() > kMostTacticTags)
        Report(std::format("{} has tactics that carry {} tags, and {} is the most: decision.seconds_since_tactic forgets the rest",
                           DecisionProfileText(bound.Profile), carried.size(), kMostTacticTags));
}

void DecisionBindings::ReportUnusedPlans(const DecisionProfile& profile, const SelectionTable& table) const
{
    for (const DecisionOptionPlan& plan : profile.Options)
        if (!table.FindOption(plan.Option))
            Report(std::format("{} plans option '{}', which the table does not have", DecisionProfileText(profile),
                               plan.Option));
}

void DecisionBindings::ResolveEntities(BoundDecisionProfile& bound, const SelectionTable& table) const
{
    bound.Entities.clear();
    for (const std::string& name : table.Entities())
    {
        const DecisionEntityRole role = name == kDecisionEntities[0] ? DecisionEntityRole::Self
                                      : name == kDecisionEntities[1] ? DecisionEntityRole::Target
                                                                     : DecisionEntityRole::None;
        bound.Entities.push_back(role);
        if (role == DecisionEntityRole::None)
            Report(std::format("{} asks about entity '{}'; a deciding agent supplies only '{}' and '{}'",
                               DecisionProfileText(bound.Profile), name, kDecisionEntities[0], kDecisionEntities[1]));
    }
}

BoundDecisionOption DecisionBindings::ResolveOption(const World& world, const DecisionProfile& profile, std::string name,
                                                    const DecisionAction* action) const
{
    BoundDecisionOption out{ .Name = name, .TableName = std::move(name) };
    if (action == nullptr)
    {
        Report(std::format("{} has no plan for the table's option '{}'", DecisionProfileText(profile), out.Name));
        return out;
    }
    out.Action = *action;
    const std::string& claim = action->Claim.Tag;
    out.ClaimTag = ResolveTag(world, profile, std::format("option '{}' claims", out.Name), claim);
    out.Usable = claim.empty() || out.ClaimTag.IsValid();
    for (const std::string& tag : action->Tags)
        if (const GameplayTagId found = ResolveTag(world, profile, std::format("option '{}' is tagged", out.Name), tag);
            found.IsValid())
            out.Tags.push_back(found);
    return out;
}

GameplayTagId DecisionBindings::ResolveTag(const World& world, const DecisionProfile& profile, std::string_view what,
                                           std::string_view tag) const
{
    if (tag.empty())
        return {};
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const GameplayTagId found = tags != nullptr ? tags->FindTag(tag) : GameplayTagId{};
    if (!found.IsValid())
        Report(std::format("{} {} '{}', which is not a registered gameplay tag", DecisionProfileText(profile), what, tag));
    return found;
}

bool DecisionBindings::IsGranted(const World& world, EntityId agent, BoundDecisionProfile& profile,
                                 std::uint32_t option) const
{
    BoundDecisionOption& bound = profile.Options[option];
    if (!bound.Ability.IsValid())
        if (const AbilityRegistry* abilities = world.TryGetResource<AbilityRegistry>())
            bound.Ability = abilities->Find(bound.Action->Ability);
    if (IsAbilityGranted(world, agent, bound.Ability))
        return true;
    if (!bound.WarnedNotGranted && Use.Log != nullptr)
        Use.Log->Warn("{} runs option '{}' by '{}', which {}; the option is not chosen until it is",
                      DecisionProfileText(profile.Profile), bound.TableName, bound.Action->Ability,
                      bound.Ability.IsValid() ? "its agent is not granted" : "is not a defined ability");
    bound.WarnedNotGranted = true;
    return false;
}

void DecisionBindings::WarnIfBlindToHostile(const World& world, EntityId agent, BoundDecisionProfile& profile) const
{
    const SightSensor* sight = world.IsRegistered<SightSensor>() ? world.TryGet<SightSensor>(agent) : nullptr;
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    if (sight == nullptr || tags == nullptr || !sight->LooksFor.IsValid() || !profile.Hostile.IsValid()
        || tags->IsDescendantOf(profile.Hostile, sight->LooksFor) || tags->IsDescendantOf(sight->LooksFor, profile.Hostile)
        || profile.WarnedBlind)
        return;
    profile.WarnedBlind = true;
    if (Use.Log != nullptr)
        Use.Log->Warn("{} is hostile to {}, but the sight sensor of its agent looks only for {}, so it never sees a target",
                      DecisionProfileText(profile.Profile), tags->GetName(profile.Hostile), tags->GetName(sight->LooksFor));
}

DecisionBindings::BoundPlace* DecisionBindings::FindPlace(const DecisionAction& action)
{
    const auto place = std::ranges::find_if(Places, [&](const BoundPlace& bound) {
        return bound.Path == action.Position
            && std::ranges::equal(bound.Evaluation.Get().GivenParameters(), action.PositionParameters);
    });
    return place != Places.end() ? &*place : nullptr;
}

void DecisionBindings::AddPlace(const DecisionAction& action)
{
    if (!action.Position.empty() && FindPlace(action) == nullptr)
        Places.push_back(BoundPlace{ .Path = action.Position,
                                     .Evaluation = { action.Position, kCandidateEvaluationTypeName,
                                                     CandidateEvaluationBinding(action.PositionParameters) } });
}

const CandidateEvaluation* DecisionBindings::BindPlace(const World& world, const DecisionAction& action)
{
    BoundPlace* place = FindPlace(action);
    if (place == nullptr)
        return nullptr;
    Errors.clear();
    const CandidateBindEnvironment environment{ world.TryGetResource<GameplayTagRegistry>(),
                                                Use.Queries != nullptr ? &Use.Queries->Registry() : nullptr };
    if (place->Evaluation.Update(*Use.Assets, Errors, Use.Assets->CandidateOperations, environment)
        == LeasedBindingStep::Rebound)
        ReportPlace(*place);
    const CandidateEvaluation* evaluation = place->Evaluation.Get().Evaluation();
    return evaluation != nullptr && CandidateEvaluator::Fits(*evaluation, PlaceScratch) ? evaluation : nullptr;
}

void DecisionBindings::ReportPlace(const BoundPlace& place) const
{
    const std::string name = PlaceName(place.Path, place.Evaluation.Get().GivenParameters());
    const CandidateEvaluation* evaluation = place.Evaluation.Get().Evaluation();
    if (evaluation == nullptr)
    {
        Report(std::format("Decision place {} did not bind: {}", name, JoinText(Errors, "; ")));
        return;
    }
    // Slot 0 is the querier, which the evaluator fills.
    for (const CandidateSlotDesc& slot : evaluation->Slots().subspan(1))
        if (slot.Query.empty())
            Report(std::format("Decision place {} has slot '{}', which names no query to fill it", name, slot.Name));
    if (!CandidateEvaluator::Fits(*evaluation, PlaceScratch))
        Report(std::format("Decision place {} never runs: it asks for more than the {} candidates, {} criteria and {} "
                           "reachable regions a place run holds",
                           name, PlaceScratch.Limits().MaxCandidates, PlaceScratch.Limits().MaxCriteria,
                           PlaceScratch.Limits().MaxReachableRegions));
}

void DecisionBindings::Report(std::string message) const
{
    if (Use.Log != nullptr)
        Use.Log->Error("{}", message);
}

void DecisionBindings::Close()
{
    Matches.clear();
    Profiles.clear();
    Places.clear();
}
