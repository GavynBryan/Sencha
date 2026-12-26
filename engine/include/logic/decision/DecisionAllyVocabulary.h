#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <logic/decision/DecisionAllies.h>
#include <math/Vec.h>
#include <spatial/candidates/CandidatePoint.h>

#include <cstdint>
#include <optional>
#include <vector>

class World;

// What an agent's tactics, exits and places read of its allies (DecisionAllies).
class DecisionAllyQueries
{
public:
    explicit DecisionAllyQueries(const World& world)
        : Entities(&world)
    {
    }

    SENCHA_QUERY("decision.allies.count")
    SENCHA_LABEL("Allies")
    SENCHA_PHRASE("how many allies {agent} has[ within {target_within} of its target][, {kind}][, {view}]")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("How many of the agent's group are in this fight near it.")
    std::optional<std::int32_t> Count(
        SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
        SENCHA_ARG("kind") SENCHA_LABEL("Kind") AllyKind kind = AllyKind::Any,
        SENCHA_ARG("view") SENCHA_LABEL("View") AllyView view = AllyView::Any,
        SENCHA_ARG("target_within") SENCHA_LABEL("Target within")
            SENCHA_DESCRIPTION("Only allies this near the target; 0 is any distance.") SENCHA_UNITS("m") SENCHA_MIN(0)
                float targetWithin = 0.0f) const;

    SENCHA_QUERY("decision.allies.count_running")
    SENCHA_LABEL("Allies running a tactic")
    SENCHA_PHRASE("how many of {agent}'s allies run a tactic tagged {tag}[, {kind}]")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("How many of its allies are running a tactic carrying the tag.")
    std::optional<std::int32_t> CountRunning(
        SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
        SENCHA_ARG("tag") SENCHA_LABEL("Tag") GameplayTagId tag,
        SENCHA_ARG("kind") SENCHA_LABEL("Kind") AllyKind kind = AllyKind::Any) const;

    SENCHA_QUERY("decision.allies.share_arrived")
    SENCHA_LABEL("Share arrived")
    SENCHA_PHRASE("the share of {agent}'s group within {within} of where a tactic tagged {tag} sent it")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("The share of the agent and its allies, 0 to 1, that have reached where a tactic carrying the tag "
                       "sent them, while they run it or as it ends.")
    std::optional<float> ShareArrived(
        SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
        SENCHA_ARG("tag") SENCHA_LABEL("Tag") GameplayTagId tag,
        SENCHA_ARG("within") SENCHA_LABEL("Within") SENCHA_UNITS("m") SENCHA_MIN(0) float within = 2.0f) const;

    SENCHA_QUERY("decision.allies.seconds_since_seen")
    SENCHA_UNITS("s")
    SENCHA_LABEL("Seconds since the group saw")
    SENCHA_PHRASE("the time since {agent}'s group saw its target")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("Seconds since the agent or any ally saw its own target; 1000 if none has.")
    std::optional<float> SecondsSinceSeen(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.allies.target_distance")
    SENCHA_UNITS("m")
    SENCHA_LABEL("Nearest ally to the target")
    SENCHA_PHRASE("how far {agent}'s target is from the ally nearest it[, of those within {target_within}][, {kind}][, {view}]")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("Metres from the target to the ally nearest it; unavailable when no ally qualifies.")
    std::optional<float> TargetDistance(
        SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
        SENCHA_ARG("kind") SENCHA_LABEL("Kind") AllyKind kind = AllyKind::Any,
        SENCHA_ARG("view") SENCHA_LABEL("View") AllyView view = AllyView::Any,
        SENCHA_ARG("target_within") SENCHA_LABEL("Target within")
            SENCHA_DESCRIPTION("Only allies this near the target; 0 is any distance.") SENCHA_UNITS("m") SENCHA_MIN(0)
                float targetWithin = 0.0f) const;

    SENCHA_QUERY("decision.allies.nearest_target")
    SENCHA_LABEL("Where the nearest ally to the target is")
    SENCHA_PHRASE("where the ally nearest {agent}'s target stands[, of those within {target_within}][, {kind}][, {view}]")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("Where the ally nearest the target stands; unavailable when no ally qualifies.")
    std::optional<Vec3d> NearestTarget(
        SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
        SENCHA_ARG("kind") SENCHA_LABEL("Kind") AllyKind kind = AllyKind::Any,
        SENCHA_ARG("view") SENCHA_LABEL("View") AllyView view = AllyView::Any,
        SENCHA_ARG("target_within") SENCHA_LABEL("Target within")
            SENCHA_DESCRIPTION("Only allies this near the target; 0 is any distance.") SENCHA_UNITS("m") SENCHA_MIN(0)
                float targetWithin = 0.0f) const;

    SENCHA_QUERY("decision.allies.places")
    SENCHA_LABEL("Allies' places")
    SENCHA_PHRASE("the places {agent}'s allies hold[, of those within {target_within} of its target][, {kind}][, {view}]")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("Where each ally is headed, or stands.")
    std::optional<std::vector<Vec3d>> Places(
        SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
        SENCHA_ARG("kind") SENCHA_LABEL("Kind") AllyKind kind = AllyKind::Any,
        SENCHA_ARG("view") SENCHA_LABEL("View") AllyView view = AllyView::Any,
        SENCHA_ARG("target_within") SENCHA_LABEL("Target within")
            SENCHA_DESCRIPTION("Only allies this near the target; 0 is any distance.") SENCHA_UNITS("m") SENCHA_MIN(0)
                float targetWithin = 0.0f) const;

    SENCHA_QUERY("decision.allies.bearing")
    SENCHA_LABEL("Allies' bearing")
    SENCHA_PHRASE("the way {agent}'s allies lie from its target")
    SENCHA_CATEGORY("Decision / Allies")
    SENCHA_DESCRIPTION("The way the allies' places lie from the target, which a flank goes around; unavailable when "
                       "they lie on every side.")
    std::optional<CandidatePoint> Bearing(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    const World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionAllyVocabulary.sencha.h>
#endif
