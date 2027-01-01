#pragma once

#include <authored/VerbInvocation.h>
#include <core/assets/AssetId.h>
#include <ecs/EntityId.h>
#include <ecs/LeaseOwner.h>
#include <ecs/StoragePartitionId.h>
#include <math/geometry/3d/Transform3d.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <world/GravityFrame.h>

#include <optional>
#include <vector>

class World;
struct FixedLogicContext;
struct ZoneResidencyContext;

// The scenes that are here only while someone holds them: docs/gameplay/authored-api.md, "Spawning a scene".
class HeldSceneSpawns
{
public:
    explicit HeldSceneSpawns(SceneSpawnService& spawns)
        : Spawns(spawns)
    {
    }

    // Everything at the scene's top falls by `gravity`; with none, by what the scene authors.
    void Take(const LeaseOwner& owner, AssetId scene, const Transform3f& root, StoragePartitionId partition,
              const std::optional<GravityFrame>& gravity);
    void LetGo(const LeaseOwner& owner);
    [[nodiscard]] LeaseStanding StandingOf(const World& world, const LeaseOwner& owner) const;

    void FixedLogic(FixedLogicContext& context);
    void ZoneResidency(ZoneResidencyContext& context);

private:
    struct Spawned
    {
        LeaseOwner Owner;
        AssetId Scene;
        SceneSpawnId Spawn;
        StoragePartitionId Partition;
        std::optional<GravityFrame> Gravity;
        // What stood at the top of the scene when it was published. A thing taken from one of these since, such as
        // a weapon it dropped, is not one.
        std::vector<EntityId> Roots{};
        bool Published = false;
        // Its zone took some of it away, which is not the same as nobody being left.
        bool Unloaded = false;
    };

    // Once a scene is published: notes what stands at its top, gives each its gravity, and tells the clients.
    void SettleIfPublished(World& world, Spawned& spawned) const;

    SceneSpawnService& Spawns;
    std::vector<Spawned> Held;
};
