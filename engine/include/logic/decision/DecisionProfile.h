#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>
#include <logic/decision/DecisionAction.h>
#include <logic/decision/DecisionRule.h>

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

// A tactic an agent may choose, and what makes this agent choose it.
struct SENCHA_RECORD DecisionTacticUse
{
    SENCHA_FIELD("name") SENCHA_LABEL("Name") SENCHA_TOOLTIP("What the agent calls it; logs and variants name it by this.")
    SENCHA_STABLE_KEY
    std::string Name{};

    SENCHA_FIELD("tactic") SENCHA_LABEL("Tactic") SENCHA_TOOLTIP("What it does, shared by every agent that uses it.")
    SENCHA_DATA_ASSET("decision.tactic")
    std::string Tactic{};

    SENCHA_FIELD("parameters") SENCHA_LABEL("Parameters")
    SENCHA_TOOLTIP("What this agent gives the tactic's parameters, in place of their defaults.")
    SENCHA_WIDGET("cards") SENCHA_OPTIONAL
    std::vector<AuthoredParameterValue> Parameters{};

    SENCHA_FIELD("hold_for") SENCHA_LABEL("Hold for") SENCHA_TOOLTIP("Seconds it is kept once chosen.") SENCHA_UNITS("s")
    SENCHA_MIN(0) SENCHA_OPTIONAL
    float HoldFor = 0.0f;

    SENCHA_FIELD("prefers") SENCHA_LABEL("Prefers") SENCHA_TOOLTIP("What makes it score well against the others.")
    SENCHA_WIDGET("cards") SENCHA_OPTIONAL
    std::vector<DecisionRule> Prefers{};

    // Refuses a preference that only passes or fails: a tactic's needs say what must be true.
    static std::string Finish(DecisionTacticUse& use);
    bool operator==(const DecisionTacticUse&) const = default;
};

// What an agent decides with: a list of tactics, or a selection table whose options the
// game plans. A game's profile holds it SENCHA_INLINE, and with a table fills Options from
// its own option records with AddOption.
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
    // Refuses neither tactics nor a table, and both.
    static std::string Finish(DecisionProfile& profile);
    bool operator==(const DecisionProfile&) const = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionProfile.sencha.h>
#endif
