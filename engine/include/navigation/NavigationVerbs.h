#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <navigation/NavAgent.h>

#include <optional>

class World;

// The verbs give an agent its orders through RequestNavigation and
// CancelNavigation; what becomes of an order is read back with the queries.
class NavigationOperations
{
public:
    explicit NavigationOperations(World& world)
        : Entities(&world)
    {
    }

    SENCHA_VERB("navigation.move_to")
    SENCHA_LABEL("Move to")
    SENCHA_PHRASE("Send {target} to {point}")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Sends the agent to a point, replacing any order it has.")
    VerbAdmission MoveTo(
        SENCHA_TARGET("target", NavAgent) SENCHA_LABEL("Agent") SENCHA_DESCRIPTION("The agent given the order.")
            EntityId target,
        SENCHA_ARG("point") SENCHA_LABEL("Point") SENCHA_DESCRIPTION("Where to go.") Vec3d point,
        SENCHA_ARG("arrive_radius") SENCHA_LABEL("Arrive radius")
            SENCHA_DESCRIPTION("Metres from the point that count as there; zero is the default.") SENCHA_MIN(0)
                float arriveRadius = 0.0f,
        SENCHA_ARG("speed") SENCHA_LABEL("Speed") SENCHA_DESCRIPTION("The fraction of its top speed it walks at.")
            SENCHA_MIN(0) float speed = 1.0f);

    SENCHA_VERB("navigation.approach")
    SENCHA_LABEL("Approach")
    SENCHA_PHRASE("Send {target} to {subject}")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Sends the agent to an entity, replacing any order it has.")
    VerbAdmission Approach(
        SENCHA_TARGET("target", NavAgent) SENCHA_LABEL("Agent") SENCHA_DESCRIPTION("The agent given the order.")
            EntityId target,
        SENCHA_TARGET("subject") SENCHA_LABEL("Subject")
            SENCHA_DESCRIPTION("What to go to; the order fails if it goes away.") EntityId subject,
        SENCHA_ARG("follow") SENCHA_LABEL("Follow")
            SENCHA_DESCRIPTION("Keep up with it after arriving instead of ending the order.") bool follow = false,
        SENCHA_ARG("arrive_radius") SENCHA_LABEL("Arrive radius")
            SENCHA_DESCRIPTION("Metres from it that count as there; zero is the default.") SENCHA_MIN(0)
                float arriveRadius = 0.0f,
        SENCHA_ARG("speed") SENCHA_LABEL("Speed") SENCHA_DESCRIPTION("The fraction of its top speed it walks at.")
            SENCHA_MIN(0) float speed = 1.0f);

    SENCHA_VERB("navigation.stop")
    SENCHA_LABEL("Stop")
    SENCHA_PHRASE("Have {target} stop where it is")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Ends the agent's order; it stands where it is.")
    VerbAdmission Stop(SENCHA_TARGET("target", NavAgent) SENCHA_LABEL("Agent")
                           SENCHA_DESCRIPTION("The agent given the order.") EntityId target);

    SENCHA_QUERY("navigation.phase")
    SENCHA_LABEL("Navigation phase")
    SENCHA_PHRASE("how {agent}'s order stands")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Where the agent's latest order stands.")
    std::optional<NavAgentPhase> Phase(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("navigation.order_over")
    SENCHA_LABEL("Order over")
    SENCHA_PHRASE("{agent}'s order is over")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Whether the agent has no order under way: it arrived, failed, was cancelled or was never "
                       "given one.")
    std::optional<bool> OrderOver(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("navigation.failure")
    SENCHA_LABEL("Navigation failure")
    SENCHA_PHRASE("why {agent}'s order failed")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Why the agent's latest order failed; none while it has not.")
    std::optional<NavAgentFailure> Failure(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("navigation.remaining")
    SENCHA_LABEL("Distance remaining")
    SENCHA_PHRASE("how far {agent} has left to walk")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Metres of route the agent still has to walk; unavailable until its latest order is planned.")
    std::optional<float> Remaining(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("navigation.crossing_start")
    SENCHA_LABEL("Crossing start")
    SENCHA_PHRASE("where {agent}'s crossing starts")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Where the agent's centre stands to begin the crossing it is making by ability.")
    std::optional<Vec3d> CrossingStart(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("navigation.crossing_exit")
    SENCHA_LABEL("Crossing exit")
    SENCHA_PHRASE("where {agent}'s crossing ends")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Where the agent's centre stands at the end of the crossing it is making by ability.")
    std::optional<Vec3d> CrossingExit(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("navigation.crossing_anchor")
    SENCHA_LABEL("Crossing anchor")
    SENCHA_PHRASE("where {agent}'s crossing hangs from")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("The point the crossing it is making by ability hangs from; unavailable when none.")
    std::optional<Vec3d> CrossingAnchor(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("navigation.crossing_release")
    SENCHA_LABEL("Crossing release")
    SENCHA_PHRASE("where {agent}'s crossing lets go")
    SENCHA_CATEGORY("Navigation")
    SENCHA_DESCRIPTION("Where along its rope the agent lets go to drop onto the exit.")
    std::optional<Vec3d> CrossingRelease(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    World* Entities;
};

#if !defined(SENCHA_CODEGEN)
#  include <navigation/NavigationVerbs.sencha.h>
#endif
