#pragma once

#include <abilities/AbilityId.h>
#include <ecs/ComponentAnnotations.h>
#include <ecs/ComponentTraits.h>
#include <ecs/EntityId.h>
#include <logic/decision/TacticClocks.h>
#include <math/Vec.h>
#include <perception/ObservationMemory.h>

#include <cstdint>
#include <limits>
#include <tuple>
#include <type_traits>

inline constexpr std::uint32_t kNoDecisionOption = std::numeric_limits<std::uint32_t>::max();
inline constexpr std::uint32_t kNoDecisionState = std::numeric_limits<std::uint32_t>::max();

// What an entity that chooses its own options is doing and knows: its clock, its
// target, the option it chose and the ability running it, where that option sent
// it, and what it last knew of its target once memory let go. The authority's,
// rebuilt each run but for its engagement, which a save keeps.
// docs/gameplay/decision-agent.md.
struct SENCHA_COMPONENT("sencha.decision.agent")
       SENCHA_SCHEMA("DecisionAgent")
       SENCHA_SCENE_CHUNK("DCAG")
       SENCHA_SAVED
DecisionAgent
{
    bool Started = false;
    float UntilDecision = 0.0f;
    std::uint32_t Decisions = 0;

    // Which of its profile's states it is in: none until it first decides, and then its start.
    std::uint32_t State = kNoDecisionState;
    float StateSeconds = 0.0f;

    EntityId Target;
    std::uint32_t Option = kNoDecisionOption;
    float OptionSeconds = 0.0f;
    AbilityId Running;
    TacticClocks SinceTactics;

    bool HasDestination = false;
    Vec3d Destination = Vec3d::Zero();
    // Where the target was known to be when the destination was chosen.
    Vec3d DestinationTarget = Vec3d::Zero();
    float DestinationSeconds = 0.0f;
    float PositionQuality = 0.0f;
    // The option whose place evaluation chose the destination.
    std::uint32_t PlaceOption = kNoDecisionOption;

    // Options whose place evaluation found nowhere, ruled out until the clock runs down.
    std::uint64_t Unavailable = 0;
    float UnavailableSeconds = 0.0f;

    // Once it has known of a target it pursues it from what it last knew.
    SENCHA_FIELD("engaged") SENCHA_RUNTIME
    bool Engaged = false;
    SENCHA_FIELD("contact_position") SENCHA_RUNTIME
    Vec3d ContactPosition = Vec3d::Zero();
    SENCHA_FIELD("contact_velocity") SENCHA_RUNTIME
    Vec3d ContactVelocity = Vec3d::Zero();
    SENCHA_FIELD("contact_facing") SENCHA_RUNTIME
    Vec3d ContactFacing = Vec3d::Zero();
    SENCHA_FIELD("seconds_since_contact") SENCHA_RUNTIME
    float SecondsSinceContact = 0.0f;
    // Since its own eyes last saw its target.
    float SecondsSinceSeen = 1000.0f;
    // Since its target's own eyes last saw it.
    float SecondsUnseenByTarget = 1000.0f;
};

static_assert(std::is_trivially_copyable_v<DecisionAgent>);

// Whether it stands at its destination, height aside.
[[nodiscard]] bool HasArrived(const DecisionAgent& agent, const Vec3d& position, float within);

// It decides from what it remembers. Its place in a claim goes with it.
template <>
struct ComponentTraits<DecisionAgent>
{
    using DerivedComponents = std::tuple<ObservationMemory>;

    static void OnRemove(const DecisionAgent& agent, World& world, EntityId entity);
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionAgent.sencha.h>
#endif
