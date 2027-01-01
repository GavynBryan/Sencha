#pragma once

#include <gtest/gtest.h>

#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <net/ClientPrediction.h>
#include <net/PawnCommandRing.h>
#include <net/ReplicationLayout.h>
#include <prediction/PawnStateReplay.h>
#include <world/SimulationTimeline.h>

#include <cstddef>
#include <cstring>
#include <span>
#include <utility>
#include <vector>

class CharacterMoverPool;

//=============================================================================
// Whether a predicting client's replay of a pawn's ticks does what the ticks did
//
// A client re-runs the ticks the authority has not answered every time a
// snapshot arrives (docs/plans/networking.md, 7.4). A step that does something
// different the second time -- state the replay does not put back, a pose read
// as it is now rather than as it was, a count kept outside a component -- moves
// the client's own pawn at every snapshot, and no test that steps one machine
// once can see it.
//
// So this runs a stretch of ticks live, puts the pawn back where the first of
// them began, replays them as a correction would, and requires every component
// the table predicts to come back to the bytes the live ticks left. Same World,
// same machine: anything but equality is a difference nobody chose.
//=============================================================================

// The pawn, and what a replay of it needs, as a test already has them.
struct ReplayedPawn
{
    World& Entities;
    const WorldComponentSchema& Schema;
    // The table the World's components were registered into, which says what is predicted.
    const ReplicationLayout& Layout;
    CharacterMoverPool* Movers = nullptr;
    EntityId Pawn;
    float FixedDeltaSeconds = 1.0f / 60.0f;
};

namespace replay_matches_live
{
struct PredictedBytes
{
    std::string_view Name;
    ComponentTypeId Type;
    std::vector<std::byte> Bytes;
};

inline std::vector<PredictedBytes> CopyPredicted(const ReplayedPawn& pawn)
{
    std::vector<PredictedBytes> copies;
    for (const ReplicatedComponent& component : pawn.Layout.Components())
    {
        const ComponentId column = pawn.Entities.GetComponentIdByType(component.Type);
        if (!component.Predicted || !pawn.Entities.HasComponent(pawn.Pawn, column))
            continue;
        const auto* bytes =
            static_cast<const std::byte*>(std::as_const(pawn.Entities).GetComponentRaw(pawn.Pawn, column));
        copies.push_back(
            { component.Name, component.Type, std::vector<std::byte>(bytes, bytes + component.LocalSize) });
    }
    return copies;
}
} // namespace replay_matches_live

// Runs `commands` live, calling `liveTick(command)` once for each in order, then
// replays them from where the first began. `liveTick` runs the game's systems for
// that command's tick, steering the pawn by `command.Intent`; the pawn is this
// World's predicted one meanwhile, on a command timeline that is the World's own
// ticks. Every predicted component must end where the live ticks left it.
template <typename LiveTick>
void ExpectReplayMatchesLive(const ReplayedPawn& pawn, std::span<const PawnCommandTick> commands, LiveTick&& liveTick)
{
    ASSERT_FALSE(commands.empty());
    ASSERT_LE(commands.size(), PawnCommandRing::kDepth) << "longer than the window a client keeps";

    World& world = pawn.Entities;
    // Put back afterwards; one naming no entity predicts nothing, as none does.
    const PredictedSimulation* predicted = world.TryGetResource<PredictedSimulation>();
    const PredictedSimulation before = predicted != nullptr ? *predicted : PredictedSimulation{};
    world.SetResource(PredictedSimulation{ .Entity = pawn.Pawn });

    // What the authority last said: the pawn as the first tick found it.
    ClientPrediction prediction;
    prediction.Bind(pawn.Layout);
    prediction.SetPredicted(pawn.Pawn);
    for (const replay_matches_live::PredictedBytes& start : replay_matches_live::CopyPredicted(pawn))
    {
        const std::span<std::byte> shadow = prediction.AuthoritativeBytes(start.Type);
        ASSERT_EQ(shadow.size(), start.Bytes.size());
        std::memcpy(shadow.data(), start.Bytes.data(), start.Bytes.size());
        prediction.MarkSeen(start.Type);
    }

    for (const PawnCommandTick& command : commands)
    {
        prediction.Commands().Push(command);
        liveTick(command);
    }
    const std::vector<replay_matches_live::PredictedBytes> lived = replay_matches_live::CopyPredicted(pawn);

    PawnReplayRequest request;
    request.Entities = &world;
    request.Schema = &pawn.Schema;
    request.Prediction = &prediction;
    request.Movers = pawn.Movers;
    request.AckTick = commands.front().Tick - 1;
    request.FixedDeltaSeconds = pawn.FixedDeltaSeconds;
    const PawnReplayResult result = ReplayPawnState(request);

    world.SetResource(before);

    ASSERT_TRUE(result.Ran);
    ASSERT_FALSE(result.Snapped) << "the replay gave up and moved the pawn instead";
    EXPECT_EQ(result.TicksReplayed, commands.size());
    for (const replay_matches_live::PredictedBytes& live : lived)
    {
        const ComponentId column = world.GetComponentIdByType(live.Type);
        const auto* replayed = static_cast<const std::byte*>(std::as_const(world).GetComponentRaw(pawn.Pawn, column));
        ASSERT_NE(replayed, nullptr) << live.Name << " is gone after the replay";
        EXPECT_EQ(std::memcmp(replayed, live.Bytes.data(), live.Bytes.size()), 0)
            << live.Name << " is not where the live ticks left it";
    }
}
