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

    // The ground as this client had it on `tick`, and the pawn that the authority put on its own, on that.
    // Nothing for a pawn this machine cannot re-run.
    void ReturnTo(std::uint64_t tick);
    // As the pawn's own step of `tick` met it.
    void StandAsMetOn(std::uint64_t tick);

private:
    void StandAsOn(std::uint64_t tick);
    struct RiddenGround
    {
        BodyTransform There; // the authority's
        BodyTransform Here;
    };

    void CarryPawnOver(std::uint64_t tick);
    [[nodiscard]] std::optional<RiddenGround> RiddenOn(const GroundHistory::Tick& kept) const;
    // How far that put it.
    Vec3d CarryPawn(const RiddenGround& ridden, const Vec3d& velocityHere, float timeScale);
    void Stand(const GroundHistory::Body& body);

    World& Entities;
    ReplayedGround Ground;
    EntityId Pawn;
    std::vector<GroundHistory::Body> Now;
};
