#pragma once

#include <math/Vec.h>

#include <optional>

class Engine;
class SystemOrder;
class World;
class WorldPartitionRuntime;
struct FixedLogicContext;
struct FrameUpdateContext;
struct ZoneResidencyContext;

//=============================================================================
// PawnStreamingSystem
//
// The world stays loaded around the body this machine drives. The engine
// streams whatever the partition's focus is; this makes the focus the local
// player, and holds the player back from a room that is not ready. A game with
// a streamed world opts in by registering it with its engine:
//
//   ctx.Schedule.Register<PawnStreamingSystem>().Owner = &engine;
//
// Focus is set in the zone-residency hook, which runs after the partition
// updated this frame, so the sweep it feeds lands on the next update. That is
// one frame later than a focus set before the update would be, and it is the
// same wall clock either way; the dock sweep runs between successive focus
// positions, so a fast crossing is still a crossing.
//=============================================================================

// The focus half on its own: the partition streams around the body this
// machine drives, shaped like that body.
void FocusStreamingOnLocalPawn(const World& world, WorldPartitionRuntime& partition);

struct PawnStreamingSystem
{
    Engine* Owner = nullptr;

    // The held-back position is placed before movement runs on it.
    static void Order(SystemOrder& order);
    void ZoneResidency(ZoneResidencyContext& ctx);
    void FrameUpdate(FrameUpdateContext& ctx);
    void FixedLogic(FixedLogicContext& ctx);

private:
    // Set by streaming on the wall clock, consumed by the next fixed tick.
    std::optional<Vec3d> PendingSafePosition;
};
