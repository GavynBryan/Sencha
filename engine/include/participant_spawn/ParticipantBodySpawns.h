#pragma once

#include <participant/ParticipantLifecycle.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <world/GravityFrame.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Logger;
class World;
struct RestoredBodies;
struct RestoredBody;

struct ParticipantBodySpawnRequest
{
    std::string ScenePath;
    // Where the body stands and its turn about Frame's up. A fresh body stands along that up.
    Transform3f Root = Transform3f::Identity();
    // Which way is down for the body from its first tick, whatever its prefab authors.
    GravityFrame Frame{};
    StoragePartitionId Partition = StoragePartitionId::Default();
};

struct SpawnedParticipantBody
{
    EntityId Participant;
    EntityId Root;
    // The yaw it was asked to face, about its own up. None for a restored body, which keeps the aim it was saved with.
    std::optional<float> Facing;
};

// A participant's body request held as one root-owned scene spawn until it is
// assigned or ended. Game-owned over borrowed services: Close before they or the
// callbacks' captures die. World owner thread, outside queries and hooks.
class ParticipantBodySpawns
{
public:
    // Selected once per attempt. None stores nothing and schedules no retry.
    using SelectSpawn = std::function<std::optional<ParticipantBodySpawnRequest>(
        const World&, EntityId participant)>;
    // Runs once on the landed root before assignment. May add components or
    // assign the root itself; a root held as a body is never despawned here. Turning
    // its aim to Facing is the callee's.
    using PrepareBody = std::function<void(World&, const SpawnedParticipantBody&)>;
    // Bind to Engine::AssignParticipantBody to keep session projection.
    using AssignBody = std::function<ParticipantBodyChange(
        EntityId participant, EntityId body)>;

    ParticipantBodySpawns(World& world, SceneSpawnService& spawns, Logger& log,
                          SelectSpawn select, AssignBody assign,
                          PrepareBody prepare = {});
    ~ParticipantBodySpawns();
    ParticipantBodySpawns(const ParticipantBodySpawns&) = delete;
    ParticipantBodySpawns& operator=(const ParticipantBodySpawns&) = delete;
    ParticipantBodySpawns(ParticipantBodySpawns&&) = delete;
    ParticipantBodySpawns& operator=(ParticipantBodySpawns&&) = delete;

    // For a participant with no living body and no attempt in flight.
    void StartSpawn(EntityId participant);
    void Update();

    // A published group still awaiting assignment is destroyed at the next pump.
    bool CancelPending(EntityId participant);
    void CancelAllPending();
    void Close();

private:
    struct PendingSpawn
    {
        SceneSpawnId Spawn;
        std::string Path;
        // As SpawnedParticipantBody has it.
        std::optional<float> Facing;
    };
    struct Attempt
    {
        EntityId Participant;
        SceneSpawnId Spawn;
    };

    struct StartingPlace
    {
        Transform3f Root = Transform3f::Identity();
        // None for a body put back where it stood, which falls as it was saved.
        std::optional<GravityFrame> Frame;
    };

    bool NeedsBody(EntityId participant) const;
    // `gamesSpawn` when the save names no place this build finds.
    [[nodiscard]] StartingPlace PlaceOf(const RestoredBody& restored, const StartingPlace& gamesSpawn) const;
    bool MatchesPending(EntityId participant, SceneSpawnId spawn) const;
    void Settle(const Attempt& attempt);
    [[nodiscard]] RestoredBodies* RestoredBy(SceneSpawnId spawn) const;
    void EndAttempt(EntityId participant);

    World& Entities;
    SceneSpawnService& Spawns;
    Logger& Log;
    SelectSpawn Select;
    AssignBody Assign;
    PrepareBody Prepare;
    std::unordered_map<EntityId, PendingSpawn, EntityIdHash> Pending;
    std::vector<Attempt> Settling;
    bool Updating = false;
    bool Closed = false;
};
