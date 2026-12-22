#pragma once

#include <assets/data/DataAssetHandle.h>
#include <participant_spawn/ParticipantBodySpawns.h>

#include <optional>

class Engine;
class EngineSchedule;
class Logger;
class SystemOrder;
class World;
struct FrameUpdateContext;
struct PawnSettings;
struct ZoneResidencyContext;

//=============================================================================
// PawnKit
//
// From a participant to a body: which prefab the body is (pawn.settings, read
// from data/pawn.sdata), where it stands (the level's arrival point tagged
// arrival.start), and when there is somewhere for it to stand (the play zone
// has arrived). The engine decides who needs a body; the kit answers with one.
//
// A game opts in with three calls (docs/gameplay/pawn-kit.md):
//   OnRegisterVocabulary: InstallPawnVocabulary(world);
//   OnStart:              PawnKit& pawns = AddPawnKit(engine);
//   OnRegisterSystems:    RegisterPawnSystems(ctx.Schedule, pawns);
//=============================================================================
class PawnKit
{
public:
    PawnKit(Engine& engine, Logger& log);
    ~PawnKit();

    PawnKit(const PawnKit&) = delete;
    PawnKit& operator=(const PawnKit&) = delete;

    // The authored settings, loaded on first ask and held until Close. Read at
    // every use: a hot reload swaps the value under the lease.
    [[nodiscard]] const PawnSettings* Settings();

    // Which prefab and where, for a participant that needs a body. None until
    // the play zone has arrived, or with no prefab configured.
    [[nodiscard]] std::optional<ParticipantBodySpawnRequest> ChooseSpawn(const World& world, EntityId participant);

    // What the engine calls when a participant needs a body.
    void RequestBody(EntityId participant);
    // The play zone arrived: anybody admitted before it gets a body now.
    void ContentArrived();
    // The play zone is going: a request made for it must not land in the next map.
    void ContentLeaving();
    // Settles the prefab requests that landed, and says when this machine
    // starts predicting the body it drives.
    void Settle();

    void Close();

    [[nodiscard]] Engine& Host() const { return Owner; }

private:
    void Prepare(World& world, EntityId participant, EntityId root);

    Engine& Owner;
    Logger& Log;
    DataAssetCacheHandle SettingsAsset;
    bool ContentReady = false;
    EntityId Followed;
    ParticipantBodySpawns Bodies;
};

// Registers the arrival.start tag before any level loads, so a start's tag is kept.
void InstallPawnVocabulary(World& world);
[[nodiscard]] bool HasPawnVocabulary(const World& world);

// What AddPawnKit leaves on the World, so the engine's startup check can see a
// kit that was added and not registered.
struct PawnKitAdded
{
};

// Adds the kit to the engine's services and makes it the provider of bodies.
PawnKit& AddPawnKit(Engine& engine);

// Registers PawnSettlementSystem.
void RegisterPawnSystems(EngineSchedule& schedule, PawnKit& kit);

//=============================================================================
// PawnSettlementSystem
//
// Watches the play zone arrive and leave, and settles what landed, before the
// look follow and the camera present the body.
//=============================================================================
struct PawnSettlementSystem
{
    PawnKit* Kit = nullptr;

    static void Order(SystemOrder& order);
    void ZoneResidency(ZoneResidencyContext& ctx);
    void FrameUpdate(FrameUpdateContext& ctx);
};
