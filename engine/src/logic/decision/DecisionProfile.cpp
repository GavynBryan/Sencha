#include <logic/decision/DecisionProfile.h>

#include <logic/selection/SelectionTableDesc.h>

#include <algorithm>
#include <format>

namespace
{
    std::size_t CountTactics(const DecisionProfile& profile)
    {
        std::size_t count = profile.Tactics.size();
        for (const DecisionState& state : profile.States)
            count += state.Tactics.size();
        return count;
    }

    // Empty, or the first exit in `exits` that names a state the profile does not have.
    std::string CheckExitsLead(const DecisionProfile& profile, const std::vector<DecisionExit>& exits, std::string_view from)
    {
        for (const DecisionExit& exit : exits)
            if (profile.FindState(exit.To) == nullptr)
                return std::format("the exit from {} to '{}' leads to no state it has", from, exit.To);
        return {};
    }

    std::string CheckStates(const DecisionProfile& profile)
    {
        if (profile.States.size() > kMaxDecisionStates)
            return std::format("it has {} states, and {} is the most", profile.States.size(), kMaxDecisionStates);
        if (profile.FromAnyState.size() > kMaxDecisionExits)
            return std::format("it has {} exits from any state, and {} is the most", profile.FromAnyState.size(),
                               kMaxDecisionExits);
        if (!profile.Start.empty() && profile.FindState(profile.Start) == nullptr)
            return std::format("it starts in '{}', which is no state it has", profile.Start);
        for (const DecisionExit& exit : profile.FromAnyState)
            if (!exit.Tactic.empty()
                && std::ranges::none_of(profile.States, [&](const DecisionState& state) { return state.Lists(exit.Tactic); }))
                return std::format("the exit from any state when tactic '{}' is done names a tactic no state lists", exit.Tactic);
        std::string problem = CheckExitsLead(profile, profile.FromAnyState, "any state");
        for (const DecisionState& state : profile.States)
            if (problem.empty())
                problem = CheckExitsLead(profile, state.Exits, std::format("'{}'", state.Name));
        return problem;
    }
}

std::string DecisionProfile::Finish(DecisionProfile& profile)
{
    if (int{ !profile.States.empty() } + int{ !profile.Tactics.empty() } + int{ !profile.Table.empty() } != 1)
        return "it chooses from one of 'states', 'tactics' and a 'table'";
    if (profile.Tactics.empty() && profile.SwitchMargin != 0.0f)
        return "'switch_margin' is for its own tactics; each state has one, and so does a table";
    if (profile.States.empty() && (!profile.Start.empty() || !profile.FromAnyState.empty()))
        return "'start' and 'from_any_state' are for a profile with states";
    if (CountTactics(profile) > kMaxSelectionOptions)
        return std::format("at most {} tactics, counting every state's", kMaxSelectionOptions);
    if (profile.Table.empty() && profile.Name.empty())
        return "a profile with tactics needs a 'name' for logs to call it";
    return CheckStates(profile);
}

const DecisionState* DecisionProfile::FindState(std::string_view name) const
{
    const auto found = std::ranges::find(States, name, &DecisionState::Name);
    return found != States.end() ? &*found : nullptr;
}

const DecisionOptionPlan* DecisionProfile::PlanFor(std::string_view option) const
{
    const auto found = std::ranges::find(Options, option, &DecisionOptionPlan::Option);
    return found != Options.end() ? &*found : nullptr;
}

std::string DecisionProfile::AddOption(const DecisionOptionPlan& plan)
{
    if (Table.empty())
        return "option '" + plan.Option + "' plans for a table the profile does not have";
    if (PlanFor(plan.Option) != nullptr)
        return "option '" + plan.Option + "' has two plans";
    Options.push_back(plan);
    return {};
}
