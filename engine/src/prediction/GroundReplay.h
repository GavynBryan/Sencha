#pragma once

#include <prediction/GroundHistory.h>
#include <prediction/PawnStateReplay.h>

#include <cstdint>
#include <optional>
#include <vector>

// The moving ground around one replay: where it was on each tick, and back where it is when this goes.
class GroundReplay
{
public:
    GroundReplay(World& world, const ReplayedGround& ground, EntityId pawn);
    ~GroundReplay();

    GroundReplay(const GroundReplay&) = delete;
    GroundReplay& operator=(const GroundReplay&) = delete;

    // The pawn as the authority has it, from where its ground is there to where this client had that ground on `tick`.
    void CarryPawnOver(std::uint64_t tick);
    void StandAsOn(std::uint64_t tick);

private:
    struct RiddenGround
    {
        BodyTransform There; // the authority's
        BodyTransform Here;
    };

    [[nodiscard]] std::optional<RiddenGround> RiddenOn(const GroundHistory::Tick& kept) const;
    // How far that put it.
    Vec3d CarryPawn(const RiddenGround& ridden, const Vec3d& velocityHere);
    void Stand(const GroundHistory::Body& body);

    World& Entities;
    ReplayedGround Ground;
    EntityId Pawn;
    std::vector<GroundHistory::Body> Now;
};
