#include "decision/TrialVerdictProperties.h"

#include "properties/SettingProperties.h"

#include <core/text/JoinText.h>

#include <format>
#include <span>
#include <string>

namespace
{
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
    const std::string& name = trial.TacticName(*step.Does);
    return step.GoesOn ? std::format("Goes on with {}", name) : name;
}

// Every decision before the last chose a tactic that found nowhere to go.
std::string AfterTrying(const DecisionTrial& trial, std::span<const TrialStep> steps)
{
    std::vector<std::string> tried;
    for (const TrialStep& step : steps.first(steps.size() - 1))
        tried.push_back(trial.TacticName(*step.Does));
    return tried.empty() ? std::string() : std::format(", after {} found nowhere to go", JoinText(tried, " and "));
}

// The same rows whatever it does, so the controls below them stay where they are.
std::vector<PropertyNode> VerdictOf(const DecisionTrial& trial, std::span<const TrialStep> steps)
{
    std::vector<PropertyNode> verdict;
    verdict.push_back(NoteProperty("trial.does", "It does", WhatItDoes(trial, steps.back())));
    verdict.push_back(NoteProperty("trial.why", "Because", Why(trial, steps.back()) + AfterTrying(trial, steps)));
    const std::uint32_t from = steps.front().From;
    const std::uint32_t state = steps.back().State;
    if (trial.Graph().States.size() > 1)
        verdict.push_back(NoteProperty("trial.state", "It is then in",
                                       from == state ? trial.StateName(state)
                                                     : std::format("{}, from {}", trial.StateName(state), trial.StateName(from))));
    return verdict;
}
} // namespace

std::vector<PropertyNode> TrialVerdictProperties::Nodes() const
{
    return Trial.IsBound() && !Steps.empty() ? VerdictOf(Trial, Steps) : std::vector<PropertyNode>{};
}
