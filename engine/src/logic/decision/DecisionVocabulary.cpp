#include <logic/decision/DecisionVocabulary.h>

#include "VisitedPlaces.h"

#include <ecs/World.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <perception/ObservationMemory.h>
#include <perception/PerceptionVocabulary.h>
#include <physics/MotionPrediction.h>
#include <physics/PhysicsQueries.h>
#include <world/GravityFrame.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>

namespace
{
    const DecisionAgent* AgentOf(const World& world, EntityId agent)
    {
        return world.TryGetIfRegistered<DecisionAgent>(agent);
    }

    const ObservationMemoryEntry* RememberedTarget(const World& world, EntityId agent, const DecisionAgent& decision)
    {
        const ObservationMemory* memory = world.TryGetIfRegistered<ObservationMemory>(agent);
        return memory != nullptr && decision.Target.IsValid() ? FindRemembered(*memory, decision.Target) : nullptr;
    }

    const ObservationMemoryEntry* RememberedTarget(const World& world, EntityId agent)
    {
        const DecisionAgent* decision = AgentOf(world, agent);
        return decision != nullptr ? RememberedTarget(world, agent, *decision) : nullptr;
    }

    // The agent's decision once it has known of a target; null before.
    const DecisionAgent* EngagedAgent(const World& world, EntityId agent)
    {
        const DecisionAgent* decision = AgentOf(world, agent);
        return decision != nullptr && decision->Engaged ? decision : nullptr;
    }

    // From where the agent stands to where it remembers its target, or none.
    std::optional<Vec3d> TowardRememberedTarget(const World& world, EntityId agent)
    {
        const ObservationMemoryEntry* entry = RememberedTarget(world, agent);
        const WorldTransform* at = world.TryGetIfRegistered<WorldTransform>(agent);
        if (entry == nullptr || at == nullptr)
            return std::nullopt;
        return entry->Position - at->Value.Position;
    }
}

std::optional<Vec3d> DecisionQueries::Destination(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr || !decision->HasDestination)
        return std::nullopt;
    return decision->Destination;
}

std::optional<bool> DecisionQueries::Arrived(EntityId agent, float within) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    const WorldTransform* at = Entities->TryGetIfRegistered<WorldTransform>(agent);
    if (decision == nullptr || at == nullptr)
        return std::nullopt;
    return HasArrived(*decision, at->Value.Position, within);
}

std::optional<EntityId> DecisionQueries::Target(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr || !Entities->IsAlive(decision->Target))
        return std::nullopt;
    return decision->Target;
}

std::optional<bool> DecisionQueries::SeesTarget(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    return decision->Target.IsValid() && Sees(*Entities, agent, decision->Target);
}

std::optional<bool> DecisionQueries::TargetWithin(EntityId agent, double distance) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    const std::optional<Vec3d> toward = TowardRememberedTarget(*Entities, agent);
    return toward.has_value() && toward->Magnitude() <= distance;
}

std::optional<bool> DecisionQueries::TargetOnLeft(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    const std::optional<Vec3d> toward = TowardRememberedTarget(*Entities, agent);
    const WorldTransform* at = Entities->TryGetIfRegistered<WorldTransform>(agent);
    return toward.has_value() && at != nullptr && toward->Dot(at->Value.Rotation.RotateVector(Vec3d::Right())) < 0.0f;
}

std::optional<bool> DecisionQueries::HasTarget(EntityId agent) const
{
    if (AgentOf(*Entities, agent) == nullptr)
        return std::nullopt;
    return RememberedTarget(*Entities, agent) != nullptr;
}

std::optional<bool> DecisionQueries::Engaged(EntityId agent) const
{
    if (AgentOf(*Entities, agent) == nullptr)
        return std::nullopt;
    return EngagedAgent(*Entities, agent) != nullptr;
}

std::optional<float> DecisionQueries::TargetDistance(EntityId agent) const
{
    const std::optional<Vec3d> toward = TowardRememberedTarget(*Entities, agent);
    return toward ? std::optional(toward->Magnitude()) : std::nullopt;
}

std::optional<float> DecisionQueries::TargetHeight(EntityId agent) const
{
    const std::optional<Vec3d> toward = TowardRememberedTarget(*Entities, agent);
    return toward ? std::optional(toward->Y) : std::nullopt;
}

std::optional<float> DecisionQueries::TargetSpeed(EntityId agent) const
{
    const ObservationMemoryEntry* entry = RememberedTarget(*Entities, agent);
    return entry != nullptr ? std::optional(entry->Velocity.Magnitude()) : std::nullopt;
}

std::optional<float> DecisionQueries::TargetClosingSpeed(EntityId agent) const
{
    const ObservationMemoryEntry* entry = RememberedTarget(*Entities, agent);
    const std::optional<Vec3d> toward = TowardRememberedTarget(*Entities, agent);
    if (entry == nullptr || !toward)
        return std::nullopt;
    const float distance = toward->Magnitude();
    return distance > 0.0f ? -entry->Velocity.Dot(*toward / distance) : 0.0f;
}

std::optional<float> DecisionQueries::SecondsSinceContact(EntityId agent) const
{
    const DecisionAgent* decision = EngagedAgent(*Entities, agent);
    return decision != nullptr ? std::optional(decision->SecondsSinceContact) : std::nullopt;
}

std::optional<float> DecisionQueries::SecondsUnseenByTarget(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    return decision != nullptr ? std::optional(decision->SecondsUnseenByTarget) : std::nullopt;
}

std::optional<float> DecisionQueries::PositionQuality(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    return decision->HasDestination ? decision->PositionQuality : 0.0f;
}

std::optional<float> DecisionQueries::OptionSeconds(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    return decision != nullptr ? std::optional(decision->OptionSeconds) : std::nullopt;
}

std::optional<bool> DecisionQueries::RunningTactic(EntityId agent, GameplayTagId tag) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    return decision != nullptr ? std::optional(decision->SinceTactics.IsRunning(tag)) : std::nullopt;
}

std::optional<float> DecisionQueries::SecondsSinceTactic(EntityId agent, GameplayTagId tag) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    return decision != nullptr ? std::optional(decision->SinceTactics.SecondsSince(tag)) : std::nullopt;
}

std::optional<float> DecisionQueries::StateSeconds(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    return decision != nullptr && decision->State != kNoDecisionState ? std::optional(decision->StateSeconds) : std::nullopt;
}

std::optional<CandidatePoint> DecisionQueries::TargetPoint(EntityId agent) const
{
    const DecisionAgent* decision = EngagedAgent(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    if (decision->Target.IsValid() && Sees(*Entities, agent, decision->Target))
        return CandidatePoint{ .Entity = decision->Target };
    return CandidatePoint{ .Position = decision->ContactPosition, .Forward = decision->ContactFacing };
}

std::optional<Vec3d> DecisionQueries::KnownPosition(EntityId agent) const
{
    const DecisionAgent* decision = EngagedAgent(*Entities, agent);
    return decision != nullptr ? std::optional(decision->ContactPosition) : std::nullopt;
}

std::optional<CandidatePoint> DecisionQueries::ContactAhead(EntityId agent, double seconds) const
{
    const DecisionAgent* decision = EngagedAgent(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    const Vec3d& velocity = decision->ContactVelocity;
    const float speed = velocity.Magnitude();
    const float ahead = std::min(decision->SecondsSinceContact, static_cast<float>(seconds));
    return CandidatePoint{ .Position = decision->ContactPosition + velocity * ahead,
                           .Forward = speed > 0.1f ? velocity / speed : Vec3d::Zero() };
}

std::optional<Vec3d> DecisionQueries::PredictedPosition(EntityId agent, double seconds) const
{
    const DecisionAgent* decision = EngagedAgent(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    const float ahead = static_cast<float>(seconds);
    if (Physics == nullptr)
        return decision->ContactPosition + decision->ContactVelocity * ahead;
    return PredictMotion(PhysicsQueries(*Physics), decision->ContactPosition, decision->ContactVelocity, ahead,
                         decision->Target, { .Up = UpOf(*Entities, decision->Target) });
}

std::optional<std::vector<Vec3d>> DecisionQueries::Visited(EntityId agent) const
{
    if (AgentOf(*Entities, agent) == nullptr)
        return std::nullopt;
    const VisitedPlaces* visited = Entities->TryGetResource<VisitedPlaces>();
    return visited != nullptr ? visited->Recent(DecisionAgents::GroupOf(*Entities, agent)) : std::vector<Vec3d>{};
}
