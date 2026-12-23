#include "DecisionSlots.h"

#include <ecs/World.h>
#include <perception/PerceptionVocabulary.h>
#include <physics/MotionPrediction.h>
#include <physics/PhysicsQueries.h>
#include <spatial/candidates/CandidateEvaluation.h>
#include <world/transform/TransformComponents.h>

#include <algorithm>

namespace
{
    // How far ahead a predicted target is placed.
    constexpr float kPredictedSeconds = 1.2f;
    // How long a lost contact is followed on along its last motion.
    constexpr float kMaxContactSeconds = 2.0f;
}

DecisionSlots::DecisionSlots(const PhysicsWorld* physics)
    : Physics(physics)
{
    Register("target", [this](const DecisionSlotQuery& query) { return Target(query); });
    Register("target_position", [this](const DecisionSlotQuery& query) { return TargetPosition(query); });
    Register("current", [this](const DecisionSlotQuery& query) { return Current(query); });
    Register("contact", [this](const DecisionSlotQuery& query) { return Contact(query); });
    Register("self", [this](const DecisionSlotQuery& query) { return Self(query); });
    Register("predicted", [this](const DecisionSlotQuery& query) { return Predicted(query); });
}

void DecisionSlots::Register(std::string name, DecisionSlot slot)
{
    const auto found = std::ranges::find(Slots, name, &std::pair<std::string, DecisionSlot>::first);
    if (found != Slots.end())
        found->second = std::move(slot);
    else
        Slots.emplace_back(std::move(name), std::move(slot));
}

bool DecisionSlots::HasSlot(std::string_view name) const
{
    return std::ranges::find(Slots, name, &std::pair<std::string, DecisionSlot>::first) != Slots.end();
}

std::span<const CandidateSlotBinding> DecisionSlots::Bind(const CandidateEvaluation& evaluation,
                                                          const DecisionSlotQuery& query)
{
    std::size_t bound = 0;
    for (const auto& [name, slot] : Slots)
    {
        const std::optional<std::uint8_t> index = evaluation.FindSlot(name);
        if (!index || bound >= Bindings.size())
            continue;
        if (const Points points = slot(query))
            Bindings[bound++] = CandidateSlotBinding{ *index, *points };
    }
    return std::span(Bindings).first(bound);
}

// While it is in sight, the target is read where it stands; otherwise it is where it
// was known to be, facing the way it faced then.
DecisionSlots::Points DecisionSlots::Target(const DecisionSlotQuery& query)
{
    if (query.Target == nullptr && !query.Agent.Engaged)
        return std::nullopt;
    TargetPoint[0] = query.Target != nullptr && Sees(query.Entities, query.Self, query.Target->Subject)
        ? CandidatePoint{ .Entity = query.Target->Subject }
        : CandidatePoint{ .Position = query.Known, .Forward = query.Facing };
    return TargetPoint;
}

DecisionSlots::Points DecisionSlots::TargetPosition(const DecisionSlotQuery& query)
{
    if (query.Target == nullptr && !query.Agent.Engaged)
        return std::nullopt;
    TargetPositionPoint[0] = CandidatePoint{ .Position = query.Known };
    return TargetPositionPoint;
}

DecisionSlots::Points DecisionSlots::Current(const DecisionSlotQuery& query)
{
    if (!query.Agent.HasDestination)
        return std::nullopt;
    CurrentPoint[0] = CandidatePoint{ .Position = query.Agent.Destination };
    return CurrentPoint;
}

// Where a lost contact would be had it kept going, for a while.
DecisionSlots::Points DecisionSlots::Contact(const DecisionSlotQuery& query)
{
    if (!query.Agent.Engaged)
        return std::nullopt;
    const float ahead = std::min(query.Agent.SecondsSinceContact, kMaxContactSeconds);
    const float speed = query.Agent.ContactVelocity.Magnitude();
    ContactPoint[0] = CandidatePoint{ .Position = query.Agent.ContactPosition + query.Agent.ContactVelocity * ahead,
                                      .Forward = speed > 0.1f ? query.Agent.ContactVelocity / speed : Vec3d::Zero() };
    return ContactPoint;
}

DecisionSlots::Points DecisionSlots::Self(const DecisionSlotQuery& query)
{
    const WorldTransform* pose = query.Entities.TryGet<WorldTransform>(query.Self);
    SelfPoint[0] = pose != nullptr ? CandidatePoint{ .Position = pose->Value.Position } : CandidatePoint{};
    return SelfPoint;
}

DecisionSlots::Points DecisionSlots::Predicted(const DecisionSlotQuery& query)
{
    if (!query.Agent.Engaged)
        return std::nullopt;
    const Vec3d& velocity = query.Agent.ContactVelocity;
    PredictedPoint[0] = CandidatePoint{
        .Position = Physics != nullptr
            ? PredictMotion(PhysicsQueries(*Physics), query.Known, velocity, kPredictedSeconds, query.Agent.Target)
            : query.Known + velocity * kPredictedSeconds };
    return PredictedPoint;
}
