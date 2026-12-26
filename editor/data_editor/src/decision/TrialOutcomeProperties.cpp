#include "decision/TrialOutcomeProperties.h"

#include "properties/SettingProperties.h"

#include <core/text/JoinText.h>

#include <cmath>
#include <format>
#include <utility>

namespace
{
const std::string& TacticName(const DecisionTrial& trial, std::uint32_t option)
{
    return trial.Graph().Tactics[option].Name;
}

const std::string& StateName(const DecisionTrial& trial, std::uint32_t state)
{
    return trial.Graph().States[state].Name;
}

std::string AnswerText(const TrialQuestion& question, const SelectionTraceValue& value)
{
    switch (value.Status)
    {
    case SelectionValueStatus::NotEvaluated: return "not asked";
    case SelectionValueStatus::Unmeasured:   return "no answer";
    case SelectionValueStatus::Measured:     break;
    }
    if (question.Kind == DataFieldKind::Bool)
        return value.Value != 0.0f ? "yes" : "no";
    return question.Units.empty() ? std::format("{:.3g}", value.Value) : std::format("{:.3g} {}", value.Value, question.Units);
}

std::string BoundsText(const TrialQuestion& question, const ValueBounds& bounds)
{
    if (question.Kind == DataFieldKind::Bool)
        return bounds.Admits(1.0) ? "yes" : "no";
    std::vector<std::string> ends;
    if (std::isfinite(bounds.Min))
        ends.push_back(std::format("at least {:g}", bounds.Min));
    if (std::isfinite(bounds.Max))
        ends.push_back(std::format("at most {:g}", bounds.Max));
    return JoinText(ends, " and ");
}

std::string RuleText(const TrialQuestion& question, const ConsiderationRule& rule, const SelectionTraceValue& value,
                     bool rejects)
{
    std::string text = AnswerText(question, value);
    if (rule.Mode == ConsiderationMode::Require)
        text += std::format(", needs {}", BoundsText(question, rule.Bounds));
    else if (value.Status != SelectionValueStatus::NotEvaluated && !rejects)
        text += std::format(", worth {:.2f} of 1, weight {:g}", value.Output, rule.Weight);
    return rejects ? text + ": this rules it out" : text;
}

// Each rule of an option with what it came to; none for an option nothing asked about.
std::vector<PropertyNode> RuleNodes(const DecisionTrial& trial, const SelectionTrace& trace, std::uint32_t option,
                                    const std::string& key)
{
    const SelectionTraceOption& traced = trace.Options[option];
    std::vector<PropertyNode> nodes;
    if (!traced.Weighed)
        return nodes;
    const std::vector<SelectionConsideration>& rules = trial.Table().Options()[option].Considerations;
    for (std::uint32_t index = 0; index < rules.size(); ++index)
    {
        const TrialQuestion& question = trial.Questions()[rules[index].Question];
        nodes.push_back(NoteProperty(std::format("{}:{}", key, index), question.Words,
                                     RuleText(question, rules[index].Rule, trace.Values[traced.FirstValue + index],
                                              traced.RejectedBy == index)));
    }
    return nodes;
}

// A line that opens onto `rules`, or stands alone without any.
PropertyNode OverRules(std::string key, const std::string& what, const std::string& verdict, std::vector<PropertyNode> rules)
{
    if (rules.empty())
        return NoteProperty(std::move(key), what, verdict);
    PropertyNode node = GroupProperty(std::move(key), std::format("{}: {}", what, verdict), std::move(rules));
    node.Descriptor.Folded = true;
    return node;
}

std::string TacticText(const SelectionTraceOption& traced, TacticBar bar)
{
    switch (bar)
    {
    case TacticBar::ClaimFull:    return "no room for it";
    case TacticBar::ClaimUnknown: return "never runs, its claim is not a tag of the project's";
    case TacticBar::NowhereToGo:  return "finds nowhere to go";
    case TacticBar::None:         break;
    }
    if (!traced.Weighed)
        return "not looked at";
    return traced.Qualified ? std::format("scores {:.2f}", traced.Score) : std::string("cannot run");
}

std::string ExitText(DecisionExitOutcome outcome)
{
    switch (outcome)
    {
    case DecisionExitOutcome::NotReached:      return "not looked at, one before it was taken";
    case DecisionExitOutcome::Taken:           return "taken";
    case DecisionExitOutcome::NotNow:          return "what it waits for has not happened";
    case DecisionExitOutcome::MustStay:        return "it may not leave yet, and this does not interrupt";
    case DecisionExitOutcome::ConditionFailed: return "not now";
    case DecisionExitOutcome::NothingToRun:    return "nothing there could run";
    }
    return {};
}

std::string ExitLabel(const DecisionTrial& trial, const BoundDecisionExit& exit)
{
    std::string label = "To " + StateName(trial, exit.To);
    if (exit.On == DecisionExitEvent::NothingPossible)
        label += ", with nothing possible";
    else if (exit.On == DecisionExitEvent::Done)
        label += exit.Tactic ? std::format(", when {} is done", TacticName(trial, *exit.Tactic)) : std::string(", when done");
    return label;
}

std::string WhyChosen(const DecisionTrial& trial, const TrialStep& step)
{
    const SelectionGroup& tactics = trial.Graph().States[step.State].Tactics;
    const SelectionResult& choice = step.Outcome.Choice;
    switch (choice.Decision)
    {
    case SelectionDecision::Committed:
        return std::format("It is held for {:g} s once chosen", trial.Table().Options()[choice.Option].CommitSeconds);
    case SelectionDecision::WithinMargin:
        return std::format("Nothing beats it by more than {:g}", tactics.SwitchMargin);
    case SelectionDecision::Chosen: break;
    }
    switch (tactics.Mode)
    {
    case SelectionMode::Best:         return "It scores best";
    case SelectionMode::PickFromBand: return std::format("Drawn from those within {:g} of the best", tactics.BandWidth);
    case SelectionMode::First:        return "It is the first that can run";
    }
    return {};
}

std::string Why(const DecisionTrial& trial, const TrialStep& step)
{
    if (!step.Does)
        return "None of its tactics can run";
    return step.Outcome.Held ? "It commits, so nothing else is weighed" : WhyChosen(trial, step);
}

std::string WhatItDoes(const DecisionTrial& trial, const TrialStep& step)
{
    if (!step.Does)
        return "Nothing";
    const std::string& name = TacticName(trial, *step.Does);
    return step.GoesOn ? std::format("Goes on with {}", name) : name;
}

// Every decision before the last chose a tactic that found nowhere to go.
std::vector<PropertyNode> VerdictOf(const DecisionTrial& trial, std::span<const TrialStep> steps)
{
    std::vector<PropertyNode> verdict;
    for (std::size_t index = 0; index + 1 < steps.size(); ++index)
        verdict.push_back(NoteProperty(std::format("trial.tried:{}", index), "It tries",
                                       std::format("{}, which finds nowhere to go", TacticName(trial, *steps[index].Does))));
    verdict.push_back(NoteProperty("trial.does", "It does", WhatItDoes(trial, steps.back())));
    verdict.push_back(NoteProperty("trial.why", "Because", Why(trial, steps.back())));
    const std::uint32_t from = steps.front().From;
    const std::uint32_t state = steps.back().State;
    if (trial.Graph().States.size() > 1)
        verdict.push_back(NoteProperty("trial.state", "In state",
                                       from == state ? StateName(trial, state)
                                                     : std::format("{}, from {}", StateName(trial, state), StateName(trial, from))));
    return verdict;
}

// Whether its conditions were asked for its own sake.
bool WasJudged(DecisionExitOutcome outcome)
{
    return outcome == DecisionExitOutcome::Taken || outcome == DecisionExitOutcome::ConditionFailed
        || outcome == DecisionExitOutcome::NothingToRun;
}

PropertyNode ExitsOf(const DecisionTrial& trial, const TrialStep& step, const std::string& group)
{
    PropertyNode exits = GroupProperty(group, std::format("Ways out of {}", StateName(trial, step.From)));
    const std::vector<BoundDecisionExit>& ways = trial.Graph().States[step.From].Exits;
    for (std::size_t index = 0; index < ways.size(); ++index)
    {
        const std::string key = std::format("{}:{}", group, index);
        std::vector<PropertyNode> rules;
        if (WasJudged(step.Exits[index]) && ways[index].Condition)
            rules = RuleNodes(trial, step.Trace, *ways[index].Condition, key);
        exits.Children.push_back(OverRules(key, ExitLabel(trial, ways[index]), ExitText(step.Exits[index]), std::move(rules)));
    }
    return exits;
}

// Of each decision that left a state, or of the first when none did.
std::vector<PropertyNode> WaysOut(const DecisionTrial& trial, std::span<const TrialStep> steps)
{
    std::vector<PropertyNode> ways;
    for (std::size_t index = 0; index < steps.size(); ++index)
        if (steps[index].Outcome.Exit)
            ways.push_back(ExitsOf(trial, steps[index], std::format("trial.exits:{}", index)));
    if (ways.empty() && !steps.front().Exits.empty())
        ways.push_back(ExitsOf(trial, steps.front(), "trial.exits:0"));
    return ways;
}

PropertyNode TacticsOf(const DecisionTrial& trial, const TrialStep& step)
{
    const BoundDecisionState& state = trial.Graph().States[step.State];
    PropertyNode tactics =
        GroupProperty("trial.tactics", state.Name.empty() ? std::string("Its tactics") : std::format("Tactics of {}", state.Name));
    for (std::uint32_t option = state.Tactics.First; state.Tactics.Contains(option); ++option)
    {
        const std::string key = std::format("trial.tactic:{}", option);
        tactics.Children.push_back(OverRules(key, TacticName(trial, option), TacticText(step.Trace.Options[option], step.Bars[option]),
                                             RuleNodes(trial, step.Trace, option, key)));
    }
    return tactics;
}
} // namespace

std::vector<PropertyNode> TrialOutcomeProperties::Nodes() const
{
    if (!Trial.IsBound() || Steps.empty())
        return {};
    std::vector<PropertyNode> nodes = VerdictOf(Trial, Steps);
    for (PropertyNode& exits : WaysOut(Trial, Steps))
        nodes.push_back(std::move(exits));
    if (!Steps.back().Outcome.Held && Trial.Graph().States[Steps.back().State].Tactics.Count > 0)
        nodes.push_back(TacticsOf(Trial, Steps.back()));
    return nodes;
}
