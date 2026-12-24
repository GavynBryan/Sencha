#include <logic/decision/DecisionProfile.h>

#include <logic/selection/SelectionTableDesc.h>

#include <algorithm>
#include <format>

std::string DecisionTacticUse::Finish(DecisionTacticUse& use)
{
    for (const DecisionRule& preference : use.Prefers)
        if (preference.Consideration.Rule.Mode != ConsiderationMode::Score)
            return "preference '" + preference.Consideration.Query
                + "' only passes or fails ('require'), which is the tactic's to say in its needs";
    return {};
}

std::string DecisionProfile::Finish(DecisionProfile& profile)
{
    if (profile.Tactics.empty() == profile.Table.empty())
        return "it chooses from 'tactics' or from a 'table'";
    if (profile.Tactics.empty() && profile.SwitchMargin != 0.0f)
        return "'switch_margin' is for tactics; a table has its own";
    if (profile.Tactics.size() > kMaxSelectionOptions)
        return std::format("at most {} tactics", kMaxSelectionOptions);
    if (!profile.Tactics.empty() && profile.Name.empty())
        return "a profile with tactics needs a 'name' for logs to call it";
    return {};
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
