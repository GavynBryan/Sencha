#pragma once

#include <core/assets/AssetId.h>
#include <core/identity/Id.h>
#include <core/json/JsonValue.h>
#include <ecs/StoragePartitionId.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/identity/PersistableRef.h>
#include <zone/ZoneStateScope.h>

#include <cstdint>
#include <span>
#include <vector>

class World;

// A gained member written from its source, made by the spawn service once its zone is attached:
// docs/gameplay/saves.md, "What a zone gained".
struct GainedSpawnRequest
{
    ZoneStateScope Scope{};
    StoragePartitionId Partition{};
    PersistentEntityId Id{};
    AssetId Source{};
    Transform3f Root = Transform3f::Identity();
    JsonValue Patch{};
    // Never made yet: `Root` is where its scene is placed, not where its root stood, and `AskedAtEntity`, if any, is
    // told how it ends.
    bool New = false;
    PersistableRef AskedAtEntity{};
    bool Replicated = false;
    // Made or failed, and whoever asked has yet to hear of it.
    bool Ended = false;
};

// World resource a zone's import fills and the engine's GainedMemberSpawns empties, so a capture
// keeps a member whose spawn has not landed and a record held by it waits for it.
class GainedSpawnRequests
{
public:
    void Add(GainedSpawnRequest request);
    void Remove(ZoneStateScope scope, PersistentEntityId id);
    void MarkEnded(ZoneStateScope scope, PersistentEntityId id);
    // At its zone's detach: the store keeps what was not made yet.
    void ForgetZone(ZoneStateScope scope);
    // At a level change, after which nothing asked for before it is wanted or missed.
    void Clear()
    {
        Waiting.clear();
        ++Clears;
    }
    [[nodiscard]] std::uint32_t TimesCleared() const { return Clears; }

    [[nodiscard]] bool Awaits(ZoneStateScope scope, PersistentEntityId id) const;
    [[nodiscard]] bool AwaitsHolder(PersistentEntityId id) const;
    [[nodiscard]] std::span<const GainedSpawnRequest> Entries() const { return Waiting; }

private:
    std::vector<GainedSpawnRequest> Waiting;
    std::uint32_t Clears = 0;
};

void RequestGainedSpawn(World& world, GainedSpawnRequest request);
