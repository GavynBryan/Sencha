#pragma once

#include <ecs/EntityId.h>
#include <logic/decision/DecisionProfile.h>
#include <logic/decision/TacticTable.h>

#include <cstdint>
#include <string>
#include <vector>

class World;

enum class DecisionAgentLackKind : std::uint8_t
{
    // Nothing tells it of a target: no sensor, and no group that shares what others sense.
    Senses,
    // Its sight sensor looks for another tag than its profile's hostile one.
    SightOfHostile,
    // It is not granted an ability a tactic runs.
    Ability,
    // A tactic runs an ability that nothing defines, or whose file does not resolve.
    UndefinedAbility,
    // An ability a tactic runs needs a component it does not have.
    Component,
    // It walks no navigation build profile.
    BuildProfile,
    // A tactic claims a place within a group, or something asks of allies, and it is in none.
    Group,
};

struct DecisionAgentLack
{
    DecisionAgentLackKind Kind = DecisionAgentLackKind::Senses;
    // The hostile tag, an ability's asset path or a Component's stable name; empty for the rest.
    std::string Subject{};
    // What it lacks and what comes of it, to follow "the agent".
    std::string Text{};

    bool operator==(const DecisionAgentLack&) const = default;
};

// What `agent` must have for `profile` to work on it and does not, asked of the entity as it stands. `tactics` is the
// profile's table, bound; without one, only the senses are asked about.
[[nodiscard]] std::vector<DecisionAgentLack> FindDecisionAgentLacks(const World& world, EntityId agent,
                                                                    const DecisionProfile& profile,
                                                                    const TacticTable& tactics);
