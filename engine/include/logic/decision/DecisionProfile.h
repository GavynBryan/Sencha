#pragma once

#include <authored/AuthoredAnnotations.h>
#include <logic/decision/DecisionAction.h>
#include <logic/decision/DecisionState.h>

#include <string>
#include <string_view>
#include <vector>

// How an agent carries out one of its table's options. A game's option record
// holds it SENCHA_INLINE, beside what the game keeps per option.
struct SENCHA_RECORD DecisionOptionPlan
{
    SENCHA_FIELD("option") SENCHA_LABEL("Option") SENCHA_TOOLTIP("The table option this plan carries out.")
    std::string Option{};

    SENCHA_INLINE
    DecisionAction Action{};

    bool operator==(const DecisionOptionPlan&) const = default;
};

// What an agent decides with: states and the exits between them, a list of tactics, or a
// selection table whose options the game plans. A game's profile holds it SENCHA_INLINE, and
// with a table fills Options from its own option records with AddOption.
struct SENCHA_RECORD DecisionProfile
{
    SENCHA_FIELD("hostile") SENCHA_LABEL("Hostile") SENCHA_TOOLTIP("Subjects carrying this tag are targets.")
    SENCHA_GAMEPLAY_TAG
    std::string Hostile{};

    SENCHA_FIELD("name") SENCHA_LABEL("Name") SENCHA_TOOLTIP("What logs call it.") SENCHA_OPTIONAL
    std::string Name{};

    SENCHA_FIELD("tactics") SENCHA_LABEL("Tactics") SENCHA_TOOLTIP("What it chooses among. The best score wins.")
    SENCHA_WIDGET("cards") SENCHA_OPTIONAL
    std::vector<DecisionTacticUse> Tactics{};

    SENCHA_FIELD("switch_margin") SENCHA_LABEL("Switch margin")
    SENCHA_TOOLTIP("How much more another tactic must score to replace the current one.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float SwitchMargin = 0.0f;

    SENCHA_FIELD("start") SENCHA_LABEL("Start") SENCHA_TOOLTIP("The state it starts in; the first listed when empty.")
    SENCHA_OPTIONAL
    std::string Start{};

    SENCHA_FIELD("from_any_state") SENCHA_LABEL("From any state")
    SENCHA_TOOLTIP("Exits every state has, looked at before its own.") SENCHA_WIDGET("cards") SENCHA_OPTIONAL
    std::vector<DecisionExit> FromAnyState{};

    SENCHA_FIELD("states") SENCHA_LABEL("States")
    SENCHA_TOOLTIP("The situations it can be in, in place of one list of tactics.") SENCHA_WIDGET("cards") SENCHA_OPTIONAL
    std::vector<DecisionState> States{};

    SENCHA_FIELD("table") SENCHA_LABEL("Table") SENCHA_TOOLTIP("Where the options come from, in place of tactics.")
    SENCHA_DATA_ASSET("selection.table") SENCHA_OPTIONAL
    std::string Table{};

    SENCHA_FIELD("decision_seconds") SENCHA_LABEL("Decision interval") SENCHA_TOOLTIP("Seconds between decisions.")
    SENCHA_MIN(0) SENCHA_OPTIONAL
    float DecisionSeconds = 0.25f;

    SENCHA_FIELD("unavailable_seconds") SENCHA_LABEL("Unavailable seconds")
    SENCHA_TOOLTIP("Seconds an option with nowhere to go stays ruled out.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float UnavailableSeconds = 1.0f;

    std::vector<DecisionOptionPlan> Options{};

    [[nodiscard]] const DecisionOptionPlan* PlanFor(std::string_view option) const;
    // Empty, or why the plan cannot join: there is no table, or its option already has a plan.
    [[nodiscard]] std::string AddOption(const DecisionOptionPlan& plan);
    [[nodiscard]] const DecisionState* FindState(std::string_view name) const;
    // Refuses all but one of states, tactics and a table, and an exit to a state it does not have.
    static std::string Finish(DecisionProfile& profile);
    bool operator==(const DecisionProfile&) const = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionProfile.sencha.h>
#endif
