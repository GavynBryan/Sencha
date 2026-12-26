#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>

#include <cstdint>
#include <string>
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

// How an option is carried out: the ability it runs, where that goes, and what it claims.
struct SENCHA_RECORD DecisionAction
{
    // The agent must be granted it.
    SENCHA_FIELD("ability") SENCHA_LABEL("Ability") SENCHA_TOOLTIP("The ability the option runs.")
    SENCHA_DATA_ASSET("ability.definition")
    std::string Ability{};

    SENCHA_FIELD("position") SENCHA_LABEL("Position") SENCHA_TOOLTIP("Chooses where the option goes.")
    SENCHA_DATA_ASSET("candidates.evaluation") SENCHA_OPTIONAL
    std::string Position{};

    SENCHA_FIELD("position_parameters") SENCHA_LABEL("Position settings")
    SENCHA_TOOLTIP("What the option gives the position's parameters, in place of their defaults.")
    SENCHA_WIDGET("cards") SENCHA_PARAMETERS_OF("position") SENCHA_OPTIONAL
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

    SENCHA_FIELD("tags") SENCHA_LABEL("Tags") SENCHA_TOOLTIP("What the game knows the option by, such as an attack.")
    SENCHA_GAMEPLAY_TAG SENCHA_OPTIONAL
    std::vector<std::string> Tags{};

    static std::string Finish(DecisionAction& action);
    bool operator==(const DecisionAction&) const = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionAction.sencha.h>
#endif
