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
        bound.Table = { profile->Table, kSelectionTableTypeName };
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
    const LeasedBindingStep step =
        bound.Table.Update(*Use.Assets, queries, world.TryGetResource<GameplayTagRegistry>(), Errors);
    if (step != LeasedBindingStep::Rebound)
        return;
    if (const SelectionTable* table = bound.BoundTable())
        Resolve(world, bound, *table);
    else
        Report(std::format("Decision table '{}' did not bind: {}", bound.Profile.Table, JoinText(Errors, "; ")));
}

void DecisionBindings::Resolve(const World& world, BoundDecisionProfile& bound, const SelectionTable& table)
{
    ResolveEntities(bound, table);
    bound.Hostile = ResolveTag(world, table, "is hostile to", bound.Profile.Hostile);
    bound.Options.clear();
    for (const SelectionOption& option : table.Options())
        bound.Options.push_back(ResolveOption(world, bound, table, option));
    for (const DecisionOptionPlan& plan : bound.Profile.Options)
        if (!table.FindOption(plan.Option))
            Report(std::format("Decision profile for table '{}' plans option '{}', which the table does not have",
                               table.Name(), plan.Option));
    AddPlaces(bound.Profile);
    if (Hooks.Bound)
        Hooks.Bound(bound.Profile);
}

void DecisionBindings::ResolveEntities(BoundDecisionProfile& bound, const SelectionTable& table) const
{
    bound.Entities.clear();
    for (const std::string& name : table.Entities())
    {
        const DecisionEntityRole role = name == "querier" ? DecisionEntityRole::Self
                                      : name == "target"  ? DecisionEntityRole::Target
                                                          : DecisionEntityRole::None;
        bound.Entities.push_back(role);
        if (role == DecisionEntityRole::None)
            Report(std::format("Decision table '{}' names entity '{}'; a deciding agent supplies "
                               "only 'querier' and 'target'",
                               table.Name(), name));
    }
}

BoundDecisionOption DecisionBindings::ResolveOption(const World& world, const BoundDecisionProfile& bound,
                                                    const SelectionTable& table, const SelectionOption& option) const
{
    BoundDecisionOption out;
    out.Plan = bound.Profile.PlanFor(option.Name);
    if (out.Plan == nullptr)
    {
        Report(std::format("Decision table '{}' option '{}' has no plan in its profile", table.Name(), option.Name));
        return out;
    }
    const std::string& claim = out.Plan->Claim.Tag;
    out.ClaimTag = ResolveTag(world, table, std::format("option '{}' claims", option.Name), claim);
    out.Usable = claim.empty() || out.ClaimTag.IsValid();
    return out;
}

GameplayTagId DecisionBindings::ResolveTag(const World& world, const SelectionTable& table, std::string_view what,
                                           std::string_view tag) const
{
    if (tag.empty())
        return {};
    const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>();
    const GameplayTagId found = tags != nullptr ? tags->FindTag(tag) : GameplayTagId{};
    if (!found.IsValid())
        Report(std::format("Decision profile for table '{}' {} '{}', which is not a registered gameplay tag", table.Name(),
                           what, tag));
    return found;
}

bool DecisionBindings::IsGranted(const World& world, EntityId agent, BoundDecisionProfile& profile,
                                 std::uint32_t option) const
{
    BoundDecisionOption& bound = profile.Options[option];
    if (!bound.Ability.IsValid())
        if (const AbilityRegistry* abilities = world.TryGetResource<AbilityRegistry>())
            bound.Ability = abilities->Find(bound.Plan->Ability);
    if (IsAbilityGranted(world, agent, bound.Ability))
        return true;
    if (!bound.WarnedNotGranted && Use.Log != nullptr)
        Use.Log->Warn("Decision profile for table '{}' runs option '{}' by '{}', which {}; the option is not chosen until "
                      "it is",
                      profile.Profile.Table, bound.Plan->Option, bound.Plan->Ability,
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
        Use.Log->Warn("Decision profile for table '{}' is hostile to {}, but the sight sensor of its agent looks only "
                      "for {}, so it never sees a target",
                      profile.Profile.Table, tags->GetName(profile.Hostile), tags->GetName(sight->LooksFor));
}

DecisionBindings::BoundPlace* DecisionBindings::FindPlace(const DecisionOptionPlan& plan)
{
    const auto place = std::ranges::find_if(Places, [&](const BoundPlace& bound) {
        return bound.Path == plan.Position
            && std::ranges::equal(bound.Evaluation.Get().GivenParameters(), plan.PositionParameters);
    });
    return place != Places.end() ? &*place : nullptr;
}

void DecisionBindings::AddPlaces(const DecisionProfile& profile)
{
    for (const DecisionOptionPlan& plan : profile.Options)
        if (!plan.Position.empty() && FindPlace(plan) == nullptr)
            Places.push_back(BoundPlace{ .Path = plan.Position,
                                         .Evaluation = { plan.Position, kCandidateEvaluationTypeName,
                                                         CandidateEvaluationBinding(plan.PositionParameters) } });
}

const CandidateEvaluation* DecisionBindings::BindPlace(const World& world, const DecisionOptionPlan& plan)
{
    BoundPlace* place = FindPlace(plan);
    if (place == nullptr)
        return nullptr;
    Errors.clear();
    const CandidateBindEnvironment environment{ world.TryGetResource<GameplayTagRegistry>(),
                                                Use.Queries != nullptr ? &Use.Queries->Registry() : nullptr };
    if (place->Evaluation.Update(*Use.Assets, Use.Assets->CandidateOperations, environment, Errors)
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
