#pragma once

#include <authored/AuthoredAnnotations.h>
#include <logic/decision/DecisionState.h>

#include <string>
#include <string_view>
#include <vector>

// What an agent decides with: states and the exits between them, or one list of tactics.
// A game's profile holds it SENCHA_INLINE.
struct SENCHA_RECORD DecisionProfile
{
    SENCHA_FIELD("hostile") SENCHA_LABEL("Hostile") SENCHA_TOOLTIP("Subjects carrying this tag are targets.")
    SENCHA_GAMEPLAY_TAG
    std::string Hostile{};

    SENCHA_FIELD("name") SENCHA_LABEL("Name") SENCHA_TOOLTIP("What logs call it.")
    std::string Name{};

    SENCHA_FIELD("tactics") SENCHA_LABEL("Tactics") SENCHA_TOOLTIP("What it chooses among. The best score wins.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("name") SENCHA_OPTIONAL
    std::vector<DecisionTacticUse> Tactics{};

    SENCHA_FIELD("switch_margin") SENCHA_LABEL("Switch margin")
    SENCHA_TOOLTIP("How much more another tactic must score to replace the current one.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float SwitchMargin = 0.0f;

    SENCHA_FIELD("start") SENCHA_LABEL("Start") SENCHA_TOOLTIP("The state it starts in; the first listed when empty.")
    SENCHA_OPTIONAL
    std::string Start{};

    SENCHA_FIELD("from_any_state") SENCHA_LABEL("From any state")
    SENCHA_TOOLTIP("Exits every state has, looked at before its own.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("to") SENCHA_OPTIONAL
    std::vector<DecisionExit> FromAnyState{};

    SENCHA_FIELD("states") SENCHA_LABEL("States")
    SENCHA_TOOLTIP("The situations it can be in, in place of one list of tactics.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("name") SENCHA_OPTIONAL
    std::vector<DecisionState> States{};

    SENCHA_FIELD("decision_seconds") SENCHA_LABEL("Decision interval") SENCHA_TOOLTIP("Seconds between decisions.")
    SENCHA_MIN(0) SENCHA_OPTIONAL
    float DecisionSeconds = 0.25f;

    SENCHA_FIELD("unavailable_seconds") SENCHA_LABEL("Unavailable seconds")
    SENCHA_TOOLTIP("Seconds an option with nowhere to go stays ruled out.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float UnavailableSeconds = 1.0f;

    SENCHA_FIELD("ally_radius") SENCHA_LABEL("Ally radius")
    SENCHA_TOOLTIP("Members of its group farther than this are not counted as allies; 0 counts them all.")
    SENCHA_UNITS("m") SENCHA_MIN(0) SENCHA_OPTIONAL
    float AllyRadius = 0.0f;

    [[nodiscard]] const DecisionState* FindState(std::string_view name) const;
    // Refuses states and tactics together, and neither, and an exit to a state it does not have.
    static std::string Finish(DecisionProfile& profile);
    bool operator==(const DecisionProfile&) const = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionProfile.sencha.h>
#endif
