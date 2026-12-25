#include "DecisionStateGraph.h"

#include <authored/AuthoredQueryRegistry.h>
#include <logic/decision/DecisionVocabulary.h>

#include <algorithm>
#include <format>

namespace
{
    [[nodiscard]] SelectionMode ModeOf(DecisionChoice choice)
    {
        switch (choice)
        {
        case DecisionChoice::Best: return SelectionMode::Best;
        case DecisionChoice::NearBest: return SelectionMode::PickFromBand;
        case DecisionChoice::First: return SelectionMode::First;
        }
        return SelectionMode::Best;
    }

    [[nodiscard]] std::uint32_t FindState(const DecisionProfile& profile, std::string_view name)
    {
        return static_cast<std::uint32_t>(profile.FindState(name) - profile.States.data());
    }

    [[nodiscard]] std::optional<std::uint32_t> FindTactic(const DecisionStateGraph& graph, const SelectionGroup& group,
                                                          std::string_view name)
    {
        for (std::uint32_t index = group.First; group.Contains(index); ++index)
            if (graph.Tactics[index].Name == name)
                return index;
        return std::nullopt;
    }

    // The option its conditions become, after every tactic.
    [[nodiscard]] std::optional<std::uint32_t> AddCondition(DecisionStateGraph& graph, const DecisionExit& exit,
                                                            std::string_view from)
    {
        if (exit.When.empty())
            return std::nullopt;
        SelectionOptionDesc& option = graph.Conditions.emplace_back();
        option.Name = std::format("exit from {} to {}", from, exit.To);
        for (const DecisionRule& rule : exit.When)
            option.Considerations.push_back(rule.Consideration);
        return static_cast<std::uint32_t>(graph.Tactics.size() + graph.Conditions.size() - 1);
    }

    // Leaves out an exit that could never be taken from `state`: to itself, or once a tactic it does not list is done.
    void AddExit(const DecisionProfile& profile, const DecisionStateGraph& graph, const DecisionExit& exit,
                 std::optional<std::uint32_t> condition, std::uint32_t index, BoundDecisionState& state)
    {
        BoundDecisionExit bound{ .To = FindState(profile, exit.To), .Condition = condition, .On = exit.On,
                                 .Interrupts = exit.Interrupts };
        if (!exit.Tactic.empty())
            bound.Tactic = FindTactic(graph, state.Tactics, exit.Tactic);
        if (bound.To == index || (!exit.Tactic.empty() && !bound.Tactic))
            return;
        state.Interruptible = state.Interruptible || bound.Interrupts;
        state.Exits.push_back(bound);
    }

    void AddTactics(DecisionStateGraph& graph, const std::vector<DecisionTacticUse>& uses, SelectionGroup group,
                    std::string_view state)
    {
        group.First = static_cast<std::uint32_t>(graph.Tactics.size());
        group.Count = static_cast<std::uint32_t>(uses.size());
        for (const DecisionTacticUse& use : uses)
        {
            graph.Tactics.push_back(use);
            graph.TacticNames.push_back(state.empty() ? use.Name : std::format("{}/{}", state, use.Name));
        }
        BoundDecisionState& bound = graph.States.emplace_back();
        bound.Name = std::string(state);
        bound.Tactics = group;
    }

    void AddExits(DecisionStateGraph& graph, const DecisionProfile& profile)
    {
        for (const DecisionExit& exit : profile.FromAnyState)
        {
            const std::optional<std::uint32_t> condition = AddCondition(graph, exit, "any state");
            for (std::uint32_t index = 0; index < graph.States.size(); ++index)
                AddExit(profile, graph, exit, condition, index, graph.States[index]);
        }
        for (std::uint32_t index = 0; index < graph.States.size(); ++index)
            for (const DecisionExit& exit : profile.States[index].Exits)
                AddExit(profile, graph, exit, AddCondition(graph, exit, profile.States[index].Name), index,
                        graph.States[index]);
    }

    // Which states an agent can come to be in.
    [[nodiscard]] std::vector<bool> FindReachable(const DecisionStateGraph& graph)
    {
        std::vector<bool> reached(graph.States.size(), false);
        std::vector<std::uint32_t> next{ graph.Start };
        while (!next.empty())
        {
            const std::uint32_t state = next.back();
            next.pop_back();
            if (reached[state])
                continue;
            reached[state] = true;
            for (const BoundDecisionExit& exit : graph.States[state].Exits)
                next.push_back(exit.To);
        }
        return reached;
    }

    [[nodiscard]] bool MayHaveNothingToRun(const BoundDecisionState& state, const SelectionTable& table)
    {
        return std::ranges::all_of(table.Options().subspan(state.Tactics.First, state.Tactics.Count),
                                   [](const SelectionOption& option) {
                                       return std::ranges::any_of(option.Considerations, [](const SelectionConsideration& asked) {
                                           return asked.Rule.Mode == ConsiderationMode::Require;
                                       });
                                   });
    }

    // How long a requirement of a running time stays true; without end when nothing bounds it above.
    [[nodiscard]] double SecondsTrue(const ValueBounds& bounds)
    {
        return bounds.Max - std::max(bounds.Min, 0.0);
    }

    void FindShortConditions(const SelectionTable& table, const AuthoredQueryRegistry* queries, float decisionSeconds,
                             std::vector<std::string>& problems)
    {
        for (const SelectionOption& option : table.Options())
            for (const SelectionConsideration& asked : option.Considerations)
            {
                const SelectionQuestion& question = table.Questions()[asked.Question];
                const double seconds = SecondsTrue(asked.Rule.Bounds);
                if (asked.Rule.Mode == ConsiderationMode::Require && seconds < decisionSeconds
                    && queries->Get(question.Call.Query.Slot)->Result.Units == "s")
                    problems.push_back(std::format("'{}' wants '{}' within {:g} s, less than the {:g} s between decisions, "
                                                   "so it can be missed",
                                                   option.Name, question.Query, seconds, decisionSeconds));
            }
    }
}

DecisionStateGraph MakeDecisionStateGraph(const DecisionProfile& profile)
{
    DecisionStateGraph graph;
    if (profile.States.empty())
    {
        AddTactics(graph, profile.Tactics, { .SwitchMargin = profile.SwitchMargin }, {});
        return graph;
    }
    for (const DecisionState& state : profile.States)
    {
        AddTactics(graph, state.Tactics,
                   { .Mode = ModeOf(state.Choose), .SwitchMargin = state.SwitchMargin, .BandWidth = state.BandWidth },
                   state.Name);
        graph.States.back().StayAtLeast = state.StayAtLeast;
    }
    graph.Start = profile.Start.empty() ? 0 : FindState(profile, profile.Start);
    AddExits(graph, profile);
    return graph;
}

void FindStateTimeQuestions(DecisionStateGraph& graph, const SelectionTable& table)
{
    graph.StateTimeQuestions.clear();
    for (std::uint32_t index = 0; index < table.Questions().size(); ++index)
        if (table.Questions()[index].Query == AuthoredApiDefinition<DecisionQueries>::Name_StateSeconds)
            graph.StateTimeQuestions.push_back(index);
}

std::vector<std::string> FindDecisionStateProblems(const DecisionStateGraph& graph, const SelectionTable& table,
                                                   const AuthoredQueryRegistry* queries, float decisionSeconds)
{
    std::vector<std::string> problems;
    const std::vector<bool> reachable = FindReachable(graph);
    for (std::uint32_t index = 0; index < graph.States.size(); ++index)
    {
        const BoundDecisionState& state = graph.States[index];
        if (!reachable[index])
            problems.push_back(std::format("nothing leads to state '{}'", state.Name));
        if (graph.States.size() > 1 && state.Exits.empty() && MayHaveNothingToRun(state, table))
            problems.push_back(std::format("state '{}' can be stuck with nothing to do: every tactic in it has needs, and "
                                           "no exit leads out of it",
                                           state.Name));
    }
    FindShortConditions(table, queries, decisionSeconds, problems);
    return problems;
}
