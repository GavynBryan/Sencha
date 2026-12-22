#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>

#include <optional>

class World;

// What an ability reads of its agent's current decision (DecisionAgent), what it
// sees of its target this tick and what it remembers of it (ObservationMemory).
class DecisionQueries
{
public:
    explicit DecisionQueries(const World& world)
        : Entities(&world)
    {
    }

    SENCHA_QUERY("decision.destination")
    SENCHA_LABEL("Decision destination")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Where the agent's current option goes; unavailable when nowhere.")
    std::optional<Vec3d> Destination(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target")
    SENCHA_LABEL("Decision target")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("The agent's current target.")
    std::optional<EntityId> Target(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.sees_target")
    SENCHA_LABEL("Sees target")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent sees its target this tick; hearing it is not enough.")
    std::optional<bool> SeesTarget(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target_within")
    SENCHA_LABEL("Target within")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent remembers its target within the distance.")
    std::optional<bool> TargetWithin(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
                                     SENCHA_ARG("distance") SENCHA_LABEL("Distance") SENCHA_UNITS("m")
                                         double distance) const;

    SENCHA_QUERY("decision.target_on_left")
    SENCHA_LABEL("Target on left")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent's remembered target is to its left.")
    std::optional<bool> TargetOnLeft(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    const World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionVocabulary.sencha.h>
#endif
