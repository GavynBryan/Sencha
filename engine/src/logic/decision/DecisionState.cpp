#include <logic/decision/DecisionState.h>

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

std::string DecisionExit::Finish(DecisionExit& exit)
{
    if (exit.When.empty() && !exit.On)
        return std::format("the exit to '{}' says neither 'when' nor 'on', so it would always be taken", exit.To);
    if (!exit.Tactic.empty() && exit.On != DecisionExitEvent::Done)
        return std::format("the exit to '{}' names tactic '{}', which only an exit on 'done' does", exit.To, exit.Tactic);
    for (const DecisionRule& condition : exit.When)
        if (condition.Consideration.Rule.Mode != ConsiderationMode::Require)
            return std::format("the exit to '{}' scores '{}'; an exit's condition passes or fails ('require')", exit.To,
                               condition.Consideration.Query);
    return {};
}

bool DecisionState::Lists(std::string_view tactic) const
{
    return std::ranges::find(Tactics, tactic, &DecisionTacticUse::Name) != Tactics.end();
}

std::string DecisionState::Finish(DecisionState& state)
{
    if (state.Tactics.empty())
        return std::format("state '{}' has no tactics", state.Name);
    if (state.Exits.size() > kMaxDecisionExits)
        return std::format("state '{}' has {} exits, and {} is the most", state.Name, state.Exits.size(), kMaxDecisionExits);
    if (state.Choose == DecisionChoice::First && state.SwitchMargin != 0.0f)
        return std::format("state '{}' chooses the first that can run, so 'switch_margin' does nothing", state.Name);
    if ((state.Choose == DecisionChoice::NearBest) != (state.BandWidth > 0.0f))
        return std::format("state '{}' needs both 'choose': 'near_best' and a 'band_width' above 0, or neither", state.Name);
    for (const DecisionTacticUse& use : state.Tactics)
        if (state.Choose == DecisionChoice::First && !use.Prefers.empty())
            return std::format("state '{}' chooses the first that can run, so what tactic '{}' prefers does nothing",
                               state.Name, use.Name);
    for (const DecisionExit& exit : state.Exits)
    {
        if (exit.To == state.Name)
            return std::format("state '{}' has an exit to itself", state.Name);
        if (!exit.Tactic.empty() && !state.Lists(exit.Tactic))
            return std::format("state '{}' has an exit when tactic '{}' is done, which it does not list", state.Name,
                               exit.Tactic);
    }
    return {};
}
