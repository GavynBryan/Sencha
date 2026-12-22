#include <logic/decision/DecisionVocabulary.h>

#include <ecs/World.h>
#include <logic/decision/DecisionAgent.h>
#include <perception/ObservationMemory.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionVocabulary.h>
#include <world/transform/TransformComponents.h>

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

    // From where the agent stands to where it remembers its target, or none.
    std::optional<Vec3d> TowardRememberedTarget(const World& world, EntityId agent, const DecisionAgent& decision)
    {
        const ObservationMemoryEntry* entry = RememberedTarget(world, agent, decision);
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
    const PerceptionFrame* frame = Entities->TryGetResource<PerceptionFrame>();
    const PerceptionSenses* senses = Entities->TryGetResource<PerceptionSenses>();
    return frame != nullptr && senses != nullptr && decision->Target.IsValid()
        && frame->Find(agent, senses->Sight, decision->Target) != nullptr;
}

std::optional<bool> DecisionQueries::TargetWithin(EntityId agent, double distance) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    const std::optional<Vec3d> toward = TowardRememberedTarget(*Entities, agent, *decision);
    return toward.has_value() && toward->Magnitude() <= distance;
}

std::optional<bool> DecisionQueries::TargetOnLeft(EntityId agent) const
{
    const DecisionAgent* decision = AgentOf(*Entities, agent);
    if (decision == nullptr)
        return std::nullopt;
    const std::optional<Vec3d> toward = TowardRememberedTarget(*Entities, agent, *decision);
    const WorldTransform* at = Entities->TryGetIfRegistered<WorldTransform>(agent);
    return toward.has_value() && at != nullptr && toward->Dot(at->Value.Rotation.RotateVector(Vec3d::Right())) < 0.0f;
}
