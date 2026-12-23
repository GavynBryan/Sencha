#pragma once

#include <logic/decision/DecisionAgentSystem.h>
#include <spatial/candidates/CandidateTypes.h>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class CandidateEvaluation;
class PhysicsWorld;

// What fills the slots of a deciding agent's place evaluations, by name: the
// agent's own, built in, and what the game registers. docs/gameplay/decision-agent.md, "Slots".
class DecisionSlots
{
public:
    static constexpr std::size_t kMaxBound = 16;

    // `physics` stops a predicted target at walls and ledges; null predicts it straight on.
    explicit DecisionSlots(const PhysicsWorld* physics);
    DecisionSlots(const DecisionSlots&) = delete;
    DecisionSlots& operator=(const DecisionSlots&) = delete;

    // Replaces a slot of the same name.
    void Register(std::string name, DecisionSlot slot);
    [[nodiscard]] bool HasSlot(std::string_view name) const;
    // The slots of `evaluation` that hold points for this agent now; valid until the next call.
    [[nodiscard]] std::span<const CandidateSlotBinding> Bind(const CandidateEvaluation& evaluation,
                                                             const DecisionSlotQuery& query);

private:
    using Points = std::optional<std::span<const CandidatePoint>>;
    using OnePoint = std::array<CandidatePoint, 1>;

    [[nodiscard]] Points Target(const DecisionSlotQuery& query);
    [[nodiscard]] Points TargetPosition(const DecisionSlotQuery& query);
    [[nodiscard]] Points Current(const DecisionSlotQuery& query);
    [[nodiscard]] Points Contact(const DecisionSlotQuery& query);
    [[nodiscard]] Points Self(const DecisionSlotQuery& query);
    [[nodiscard]] Points Predicted(const DecisionSlotQuery& query);

    const PhysicsWorld* Physics;
    std::vector<std::pair<std::string, DecisionSlot>> Slots;
    std::array<CandidateSlotBinding, kMaxBound> Bindings{};
    OnePoint TargetPoint{};
    OnePoint TargetPositionPoint{};
    OnePoint CurrentPoint{};
    OnePoint ContactPoint{};
    OnePoint SelfPoint{};
    OnePoint PredictedPoint{};
};
