#include <logic/decision/DecisionProfile.h>

#include <algorithm>

std::string DecisionOptionPlan::Finish(DecisionOptionPlan& plan)
{
    if (plan.ToLastSeen && !plan.Position.empty())
        return "option '" + plan.Option + "' goes both to a chosen place and to the last seen one";
    if (plan.Position.empty() && !plan.PositionParameters.empty())
        return "option '" + plan.Option + "' gives parameters to a position it does not name";
    return {};
}

const DecisionOptionPlan* DecisionProfile::PlanFor(std::string_view option) const
{
    const auto found = std::ranges::find(Options, option, &DecisionOptionPlan::Option);
    return found != Options.end() ? &*found : nullptr;
}

std::string DecisionProfile::AddOption(const DecisionOptionPlan& plan)
{
    if (PlanFor(plan.Option) != nullptr)
        return "option '" + plan.Option + "' has two plans";
    Options.push_back(plan);
    return {};
}
