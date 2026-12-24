#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A place an option needs within the agent's group. Its capacity is Count, or
// Share of the group if that is more.
struct SENCHA_RECORD DecisionClaim
{
    SENCHA_FIELD("tag") SENCHA_LABEL("Claim") SENCHA_TOOLTIP("Which claim.") SENCHA_GAMEPLAY_TAG
    std::string Tag{};

    SENCHA_FIELD("count") SENCHA_LABEL("Count") SENCHA_TOOLTIP("Places the claim holds.") SENCHA_OPTIONAL
    std::uint32_t Count = 1;

    SENCHA_FIELD("share") SENCHA_LABEL("Share") SENCHA_TOOLTIP("Places as a share of the group, when that is more.")
    SENCHA_MIN(0) SENCHA_OPTIONAL
    float Share = 0.0f;

    bool operator==(const DecisionClaim&) const = default;
};

// How an agent carries out one of its table's options. A game's option record
// holds it SENCHA_INLINE, beside what the game keeps per option.
struct SENCHA_RECORD DecisionOptionPlan
{
    SENCHA_FIELD("option") SENCHA_LABEL("Option") SENCHA_TOOLTIP("The table option this plan carries out.")
    std::string Option{};

    // The agent must be granted it.
    SENCHA_FIELD("ability") SENCHA_LABEL("Ability") SENCHA_TOOLTIP("The ability the option runs.")
    SENCHA_DATA_ASSET("ability.definition")
    std::string Ability{};

    SENCHA_FIELD("position") SENCHA_LABEL("Position") SENCHA_TOOLTIP("Chooses where the option goes.")
    SENCHA_DATA_ASSET("candidates.evaluation") SENCHA_OPTIONAL
    std::string Position{};

    SENCHA_FIELD("position_parameters") SENCHA_LABEL("Position parameters")
    SENCHA_TOOLTIP("What the option gives the position's parameters, in place of their defaults.")
    SENCHA_WIDGET("cards") SENCHA_OPTIONAL
    std::vector<AuthoredParameterValue> PositionParameters{};

    SENCHA_FIELD("to_last_seen") SENCHA_LABEL("To last seen") SENCHA_TOOLTIP("Goes where the target was last known to be.")
    SENCHA_OPTIONAL
    bool ToLastSeen = false;

    SENCHA_FIELD("reposition_distance") SENCHA_LABEL("Reposition distance")
    SENCHA_TOOLTIP("Metres the target may move before the place is chosen again.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float RepositionDistance = 4.0f;

    SENCHA_FIELD("position_seconds") SENCHA_LABEL("Position seconds")
    SENCHA_TOOLTIP("Seconds before the place is chosen again regardless.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float PositionSeconds = 8.0f;

    SENCHA_FIELD("replace_on_arrival") SENCHA_LABEL("Replace on arrival")
    SENCHA_TOOLTIP("A place reached is spent: the option chooses its next one.") SENCHA_OPTIONAL
    bool ReplaceOnArrival = false;

    // An empty tag is none.
    SENCHA_FIELD("claim") SENCHA_LABEL("Claim")
    SENCHA_TOOLTIP("A place the option needs in a claim within the agent's group.") SENCHA_OPTIONAL
    DecisionClaim Claim{};

    SENCHA_FIELD("marks_visited") SENCHA_LABEL("Marks visited")
    SENCHA_TOOLTIP("What the option's place reaches is recorded for the group as visited.") SENCHA_OPTIONAL
    bool MarksVisited = false;

    SENCHA_FIELD("commits") SENCHA_LABEL("Commits")
    SENCHA_TOOLTIP("Once begun, nothing else is considered until its ability ends.") SENCHA_OPTIONAL
    bool Commits = false;

    static std::string Finish(DecisionOptionPlan& plan);
    bool operator==(const DecisionOptionPlan&) const = default;
};

// What an agent decides with. A game's profile holds it SENCHA_INLINE and fills
// Options from its own option records, with DecisionProfile::AddOption.
struct SENCHA_RECORD DecisionProfile
{
    SENCHA_FIELD("hostile") SENCHA_LABEL("Hostile") SENCHA_TOOLTIP("Subjects carrying this tag are targets.")
    SENCHA_GAMEPLAY_TAG
    std::string Hostile{};

    SENCHA_FIELD("table") SENCHA_LABEL("Table") SENCHA_TOOLTIP("Where the options come from.")
    SENCHA_DATA_ASSET("selection.table")
    std::string Table{};

    SENCHA_FIELD("decision_seconds") SENCHA_LABEL("Decision interval") SENCHA_TOOLTIP("Seconds between decisions.")
    SENCHA_MIN(0) SENCHA_OPTIONAL
    float DecisionSeconds = 0.25f;

    SENCHA_FIELD("unavailable_seconds") SENCHA_LABEL("Unavailable seconds")
    SENCHA_TOOLTIP("Seconds an option with nowhere to go stays ruled out.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float UnavailableSeconds = 1.0f;

    std::vector<DecisionOptionPlan> Options{};

    [[nodiscard]] const DecisionOptionPlan* PlanFor(std::string_view option) const;
    // Empty, or why the plan cannot join: its option already has one.
    [[nodiscard]] std::string AddOption(const DecisionOptionPlan& plan);
    bool operator==(const DecisionProfile&) const = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionProfile.sencha.h>
#endif
