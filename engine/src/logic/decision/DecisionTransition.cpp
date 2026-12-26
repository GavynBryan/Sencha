#include <logic/decision/DecisionTransition.h>

namespace
{
    [[nodiscard]] bool AnyCanRun(const SelectionGroup& tactics, SelectionRun& run)
    {
        for (std::uint32_t option = tactics.First; tactics.Contains(option); ++option)
            if (run.Qualifies(option))
                return true;
        return false;
    }

    [[nodiscard]] bool HasHappened(const BoundDecisionExit& exit, const BoundDecisionState& state,
                                   const DecisionProgress& progress, SelectionRun& run)
    {
        if (!exit.On)
            return true;
        if (*exit.On == DecisionExitEvent::NothingPossible)
            return !progress.Committed && !AnyCanRun(state.Tactics, run);
        return progress.Ended && state.Tactics.Contains(*progress.Ended) && (!exit.Tactic || *exit.Tactic == *progress.Ended);
    }

    // A tactic that is done has nothing left to stay for.
    [[nodiscard]] bool MayLeave(const BoundDecisionExit& exit, const BoundDecisionState& state, const DecisionAgent& agent,
                                const DecisionProgress& progress)
    {
        return exit.Interrupts || exit.On == DecisionExitEvent::Done
            || (!progress.Committed && agent.StateSeconds >= state.StayAtLeast);
    }

    // Leaves the agent in the state when one of its tactics can run or it has none, and where it was when none can.
    [[nodiscard]] bool Enter(const DecisionStateGraph& graph, std::uint32_t state, DecisionAgent& agent, SelectionRun& run)
    {
        const std::uint32_t from = agent.State;
        const float seconds = agent.StateSeconds;
        agent.State = state;
        agent.StateSeconds = 0.0f;
        run.AskAgain(graph.StateTimeQuestions);
        const SelectionGroup& tactics = graph.States[state].Tactics;
        if (tactics.Count == 0 || AnyCanRun(tactics, run))
            return true;
        agent.State = from;
        agent.StateSeconds = seconds;
        run.AskAgain(graph.StateTimeQuestions);
        return false;
    }

    [[nodiscard]] DecisionExitOutcome Try(const DecisionStateGraph& graph, const BoundDecisionExit& exit,
                                          DecisionAgent& agent, const DecisionProgress& progress, SelectionRun& run)
    {
        const BoundDecisionState& state = graph.States[agent.State];
        if (!MayLeave(exit, state, agent, progress))
            return DecisionExitOutcome::MustStay;
        if (!HasHappened(exit, state, progress, run))
            return DecisionExitOutcome::NotNow;
        if (exit.Condition && !run.Qualifies(*exit.Condition))
            return DecisionExitOutcome::ConditionFailed;
        return Enter(graph, exit.To, agent, run) ? DecisionExitOutcome::Taken : DecisionExitOutcome::NothingToRun;
    }
}

std::optional<std::uint32_t> TakeExit(const DecisionStateGraph& graph, DecisionAgent& agent,
                                      const DecisionProgress& progress, SelectionRun& run,
                                      std::vector<DecisionExitOutcome>& outcomes)
{
    const std::vector<BoundDecisionExit>& exits = graph.States[agent.State].Exits;
    outcomes.assign(exits.size(), DecisionExitOutcome::NotReached);
    for (std::uint32_t index = 0; index < exits.size(); ++index)
    {
        outcomes[index] = Try(graph, exits[index], agent, progress, run);
        if (outcomes[index] == DecisionExitOutcome::Taken)
            return index;
    }
    return std::nullopt;
}

bool HoldsWhileItLives(const DecisionStateGraph& graph, const DecisionAgent& agent, const DecisionAction* running)
{
    const BoundDecisionState* state = graph.At(agent.State);
    const bool left = state != nullptr && !state->Tactics.Contains(agent.Option);
    return !left && running != nullptr && running->Commits;
}

bool GoesOn(const BoundDecisionState& state, OptionAction had, OptionAction chosen)
{
    if (had.Action == nullptr || chosen.Action == nullptr)
        return false;
    return had.Option == chosen.Option || (!state.Tactics.Contains(had.Option) && *had.Action == *chosen.Action);
}

DecisionOutcome ChooseTactic(const DecisionStateGraph& graph, DecisionAgent& agent, const DecisionProgress& progress,
                             SelectionRun& run, std::vector<DecisionExitOutcome>& outcomes)
{
    DecisionOutcome outcome;
    outcome.Exit = TakeExit(graph, agent, progress, run, outcomes);
    outcome.Held = !outcome.Exit && progress.Committed;
    if (!outcome.Held)
        outcome.Choice = run.Choose(graph.States[agent.State].Tactics);
    return outcome;
}
