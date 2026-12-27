#pragma once

#include <ecs/EntityId.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <zone/GainedSpawnRequests.h>

#include <cstdint>
#include <vector>

class AuthoredEventDispatcher;
class LoggingProvider;
class RuntimeWorld;

// Makes each gained member asked for from its source (GainedSpawnRequests), by a zone's import or by
// scene.spawn, through the spawn service: docs/gameplay/saves.md, "What a zone gained". Owner thread, at the
// async drain.
class GainedMemberSpawns
{
public:
    // `events`, which may be null, hears how each new one ends (SceneSpawnEvents.h) and must outlive this.
    GainedMemberSpawns(RuntimeWorld& world, SceneSpawnService& spawns, LoggingProvider& logging,
                       AuthoredEventDispatcher* events);

    // Before the pump: spawns what an attached zone waits for and withdraws what nothing waits for any more.
    void Request();
    // After the pump: a published root takes its place and is kept with its zone; a failed one is forgotten
    // with what it held.
    void Settle();

private:
    struct Spawning
    {
        GainedSpawnRequest Asked;
        SceneSpawnId Spawn;
    };

    void Forget(const GainedSpawnRequest& asked, const char* why);
    void WithdrawIfForgotten(const GainedSpawnRequests& requests);
    void WithdrawIfUnasked(const GainedSpawnRequests* requests);
    // What the pump has just ended is told to the clients at once, also while whoever asked for it sleeps.
    void NoteEnded(GainedSpawnRequests& requests);
    void Keep(const GainedSpawnRequest& asked, EntityId root);
    // Nobody in a zone that sleeps hears how it ends, so it has not ended until the zone wakes.
    [[nodiscard]] bool AskersZoneSleeps(const GainedSpawnRequest& asked) const;
    // Of a new one: `root` is invalid when it could not be made.
    void AnnounceEnd(const GainedSpawnRequest& asked, EntityId root);
    // One its zone remembers is made when the zone returns, so it has not ended.
    void AnnounceWithdrawn(const GainedSpawnRequest& asked);

    RuntimeWorld& WorldState;
    SceneSpawnService& Spawns;
    LoggingProvider& Logging;
    AuthoredEventDispatcher* Events;
    std::vector<Spawning> InFlight;
    std::uint32_t TimesForgotten = 0;
};
