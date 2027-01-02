#include <anim/LimbGoalsWire.h>

#include <algorithm>
#include <array>
#include <bit>

namespace
{
constexpr LimbGoalWire LimbGoalsWire::* kGoals[] = {
    &LimbGoalsWire::G0, &LimbGoalsWire::G1, &LimbGoalsWire::G2, &LimbGoalsWire::G3,
    &LimbGoalsWire::G4, &LimbGoalsWire::G5, &LimbGoalsWire::G6, &LimbGoalsWire::G7,
};
static_assert(std::size(kGoals) == kMostLimbGoals);
constexpr std::uint32_t kKindBits = 0xFF;
constexpr std::uint32_t kAtTargetBit = 1u << 8;
} // namespace

void ReplicationCodec<LimbGoals>::ToWire(const ReplicationWireContext& context, const LimbGoals& goals,
                                         LimbGoalsWire& wire)
{
    wire = LimbGoalsWire{ .LastSequence = goals.LastSequence, .Count = goals.Count };
    for (std::size_t i = 0; i < goals.Count; ++i)
    {
        const LimbGoal& goal = goals.Held[i];
        (wire.*kGoals[i]).Entities = { { context.WireEntity(goal.Owner.Entity), goal.Owner.Key,
                                         context.WireEntity(goal.Target) } };
        (wire.*kGoals[i]).Words = { { goal.Limb, goal.Socket, goal.Sequence, std::bit_cast<std::uint32_t>(goal.Point.X),
                                      std::bit_cast<std::uint32_t>(goal.Point.Y),
                                      std::bit_cast<std::uint32_t>(goal.Point.Z),
                                      static_cast<std::uint32_t>(goal.Kind) | (goal.AtTarget ? kAtTargetBit : 0u) } };
    }
}

void ReplicationCodec<LimbGoals>::FromWire(const ReplicationWireContext& context, const LimbGoalsWire& wire,
                                           LimbGoals& goals)
{
    goals = LimbGoals{ .LastSequence = wire.LastSequence,
                       .Count = static_cast<std::uint8_t>(std::min<std::uint32_t>(wire.Count, kMostLimbGoals)) };
    for (std::size_t i = 0; i < goals.Count; ++i)
    {
        const auto& [owner, key, target] = (wire.*kGoals[i]).Entities.Values;
        const auto& [limb, socket, sequence, x, y, z, bits] = (wire.*kGoals[i]).Words.Values;
        goals.Held[i] = { .Owner = { context.LocalEntity(owner), key },
                          .Target = context.LocalEntity(target),
                          .Point = Vec3d(std::bit_cast<float>(x), std::bit_cast<float>(y), std::bit_cast<float>(z)),
                          .Limb = limb,
                          .Socket = socket,
                          .Sequence = sequence,
                          .Kind = (bits & kKindBits) == static_cast<std::uint32_t>(LimbGoalKind::Reach)
                                    ? LimbGoalKind::Reach
                                    : LimbGoalKind::Look,
                          .AtTarget = (bits & kAtTargetBit) != 0 };
    }
}
