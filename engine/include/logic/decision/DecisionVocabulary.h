#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredApiDefinition.h>
#include <ecs/EntityId.h>
#include <gameplay_tags/GameplayTagId.h>
#include <math/Vec.h>
#include <spatial/candidates/CandidatePoint.h>

#include <optional>
#include <vector>

class PhysicsWorld;
class World;

// What an agent's tactics, places and abilities read of its decision (DecisionAgent),
// what it sees of its target this tick and what it remembers of it (ObservationMemory).
class DecisionQueries
{
public:
    explicit DecisionQueries(const World& world)
        : Entities(&world)
    {
    }

    SENCHA_QUERY("decision.destination")
    SENCHA_LABEL("Decision destination")
    SENCHA_PHRASE("where {agent} is going")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Where the agent's current option goes; unavailable when nowhere.")
    std::optional<Vec3d> Destination(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.arrived")
    SENCHA_LABEL("Arrived")
    SENCHA_PHRASE("{agent} is within {within} of where it is going")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent stands where its current option goes, height aside.")
    std::optional<bool> Arrived(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
                                SENCHA_ARG("within") SENCHA_LABEL("Within") SENCHA_UNITS("m") SENCHA_MIN(0)
                                    float within = 2.0f) const;

    SENCHA_QUERY("decision.target")
    SENCHA_LABEL("Decision target")
    SENCHA_PHRASE("{agent}'s target")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("The agent's current target.")
    std::optional<EntityId> Target(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.sees_target")
    SENCHA_LABEL("Sees target")
    SENCHA_PHRASE("{agent} sees its target")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent sees its target this tick; hearing it is not enough.")
    std::optional<bool> SeesTarget(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target_within")
    SENCHA_LABEL("Target within")
    SENCHA_PHRASE("{agent}'s target is within {distance}")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent remembers its target within the distance.")
    std::optional<bool> TargetWithin(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
                                     SENCHA_ARG("distance") SENCHA_LABEL("Distance") SENCHA_UNITS("m")
                                         double distance) const;

    SENCHA_QUERY("decision.target_on_left")
    SENCHA_LABEL("Target on left")
    SENCHA_PHRASE("{agent}'s target is to its left")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent's remembered target is to its left.")
    std::optional<bool> TargetOnLeft(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.has_target")
    SENCHA_LABEL("Has target")
    SENCHA_PHRASE("{agent} has a target")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent has a target it remembers.")
    std::optional<bool> HasTarget(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.engaged")
    SENCHA_LABEL("Engaged")
    SENCHA_PHRASE("{agent} is engaged")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent has known of a target, which it goes on pursuing after memory lets go.")
    std::optional<bool> Engaged(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target_distance")
    SENCHA_UNITS("m")
    SENCHA_LABEL("Target distance")
    SENCHA_PHRASE("how far {agent}'s target is")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Metres to where the agent remembers its target.")
    std::optional<float> TargetDistance(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target_height")
    SENCHA_UNITS("m")
    SENCHA_LABEL("Target height")
    SENCHA_PHRASE("how far above {agent} its target is")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Metres the agent remembers its target above it; negative is below.")
    std::optional<float> TargetHeight(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target_speed")
    SENCHA_UNITS("m/s")
    SENCHA_LABEL("Target speed")
    SENCHA_PHRASE("how fast {agent}'s target moves")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("How fast the agent remembers its target moving, in metres a second.")
    std::optional<float> TargetSpeed(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target_closing_speed")
    SENCHA_UNITS("m/s")
    SENCHA_LABEL("Target closing speed")
    SENCHA_PHRASE("how fast {agent}'s target comes at it")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("How fast the agent remembers its target coming at it, in metres a second; negative is going away.")
    std::optional<float> TargetClosingSpeed(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.seconds_since_contact")
    SENCHA_UNITS("s")
    SENCHA_LABEL("Seconds since contact")
    SENCHA_PHRASE("the time since {agent} knew where its target was")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Seconds since the agent last knew where its target was; unavailable until it has known.")
    std::optional<float> SecondsSinceContact(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.seconds_unseen_by_target")
    SENCHA_UNITS("s")
    SENCHA_LABEL("Seconds unseen by target")
    SENCHA_PHRASE("the time since {agent}'s target saw it")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Seconds since the agent's target last saw it.")
    std::optional<float> SecondsUnseenByTarget(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.position_quality")
    SENCHA_LABEL("Position quality")
    SENCHA_PHRASE("how good the place {agent} goes to is")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("What the place the agent goes to scored when it was chosen; 0 with none, or once it is stale.")
    std::optional<float> PositionQuality(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.option_seconds")
    SENCHA_UNITS("s")
    SENCHA_LABEL("Option seconds")
    SENCHA_PHRASE("how long {agent} has held its option")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Seconds the agent has held its current option.")
    std::optional<float> OptionSeconds(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.running_tactic")
    SENCHA_LABEL("Running tactic")
    SENCHA_PHRASE("{agent} is running a tactic tagged {tag}")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Whether the agent is running a tactic carrying the tag.")
    std::optional<bool> RunningTactic(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
                                      SENCHA_ARG("tag") SENCHA_LABEL("Tag") GameplayTagId tag) const;

    SENCHA_QUERY("decision.seconds_since_tactic")
    SENCHA_UNITS("s")
    SENCHA_LABEL("Seconds since tactic")
    SENCHA_PHRASE("how long ago {agent} ended a tactic tagged {tag}")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Seconds since a tactic carrying the tag last ended; 1000 if none has, or while one runs, so its own start cannot rule it out.")
    std::optional<float> SecondsSinceTactic(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
                                            SENCHA_ARG("tag") SENCHA_LABEL("Tag") GameplayTagId tag) const;

    SENCHA_QUERY("decision.state_seconds")
    SENCHA_UNITS("s")
    SENCHA_LABEL("State seconds")
    SENCHA_PHRASE("how long {agent} has been in its state")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Seconds the agent has been in its state; unavailable until it first decides.")
    std::optional<float> StateSeconds(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.target_point")
    SENCHA_LABEL("Target point")
    SENCHA_PHRASE("where {agent} takes its target to be")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("The target itself while the agent sees it; otherwise where it was last known to be, facing as it faced then.")
    std::optional<CandidatePoint> TargetPoint(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.known_position")
    SENCHA_LABEL("Known position")
    SENCHA_PHRASE("where {agent} last knew its target to be")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Where the agent last knew its target to be.")
    std::optional<Vec3d> KnownPosition(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    SENCHA_QUERY("decision.contact_ahead")
    SENCHA_LABEL("Contact ahead")
    SENCHA_PHRASE("where {agent}'s lost target would be after {seconds}")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Where a lost target would be had it kept going, for up to the seconds.")
    std::optional<CandidatePoint> ContactAhead(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
                                               SENCHA_ARG("seconds") SENCHA_LABEL("Seconds") SENCHA_UNITS("s")
                                                   SENCHA_MIN(0) double seconds = 2.0) const;

    SENCHA_QUERY("decision.predicted_position")
    SENCHA_LABEL("Predicted position")
    SENCHA_PHRASE("where {agent}'s target will be in {seconds}")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("Where the target will be in the seconds if it keeps going, stopping at walls and ledges.")
    std::optional<Vec3d> PredictedPosition(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent,
                                           SENCHA_ARG("seconds") SENCHA_LABEL("Seconds") SENCHA_UNITS("s")
                                               SENCHA_MIN(0) double seconds = 1.2) const;

    SENCHA_QUERY("decision.visited_places")
    SENCHA_LABEL("Visited places")
    SENCHA_PHRASE("the places {agent}'s group has been")
    SENCHA_CATEGORY("Decision")
    SENCHA_DESCRIPTION("The places the agent's group has reached in the last half minute.")
    std::optional<std::vector<Vec3d>> Visited(SENCHA_ARG("agent") SENCHA_LABEL("Agent") EntityId agent) const;

    // Stops a predicted target at walls and ledges, which must outlive this; straight on without one.
    void PredictThrough(const PhysicsWorld& physics) { Physics = &physics; }

    [[nodiscard]] const World& AuthoredWorld() const { return *Entities; }

private:
    const World* Entities;
    const PhysicsWorld* Physics = nullptr;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionVocabulary.sencha.h>
#endif
