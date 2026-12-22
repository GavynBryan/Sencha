#pragma once

#include <assets/runtime/AssetPreloader.h>
#include <ecs/EntityId.h>
#include <core/console/ConsoleTypes.h>
#include <physics/ZoneCollision.h>
#include <world/LevelReference.h>
#include <world/scene/SmapFormat.h>
#include <zone/AsyncZoneLoader.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZoneId.h>
#include <zone/ZoneStateScope.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class CollisionShapeCache;
class Engine;
class Logger;
class RuntimeContent;
class RuntimeWorld;
struct StagedSidecars;
struct RuntimeZoneRecord;

//=============================================================================
// LoadedLevel
//
// What this process has loaded: one cooked scene in the play zone, or one
// partitioned world and the runtime that streams its zones. The loaders over
// the content stack belong to it, because they are only meaningful while
// something is loaded, and they go when it unloads.
//
// It loads and publishes content, and stops there. It does not activate a
// camera, admit a participant, ask for a body, choose a streaming focus after
// the first one, or touch input. Those are decisions about what a game does
// with a loaded level, and a game makes them by watching the zone-residency
// changes the load already publishes.
//
// The play zone is a convention of the cooked format rather than a choice:
// partition zero is persistent, and a single loaded scene occupies zone one.
//=============================================================================
enum class LevelResidency : std::uint8_t
{
    Unloaded,
    Loading,
    // The play zone, or the world's focus zone, is resident.
    Resident,
    // A scene load was accepted and then failed; the zone loader logged why.
    Failed,
};

// Whether an unload records the level's zone state, or leaves a level that is about to be forgotten uncaptured.
enum class UnloadedState : std::uint8_t
{
    Captured,
    Forgotten,
};

class LoadedLevel
{
public:
    LoadedLevel(Engine& engine, RuntimeContent& content, Logger& log);
    ~LoadedLevel();

    LoadedLevel(const LoadedLevel&) = delete;
    LoadedLevel& operator=(const LoadedLevel&) = delete;

    // One cooked scene into the play zone. Asynchronous: the zone is resident
    // when its Attached residency change is published, not when this returns.
    [[nodiscard]] ConsoleResult LoadScene(std::string_view mapName);

    // One cooked partitioned world, streamed around a focus. `initialFocus`
    // defaults to the start zone the world manifest declares; a caller that
    // knows better -- a saved position, a chosen spawn -- passes its own.
    [[nodiscard]] ConsoleResult LoadWorld(std::string_view worldName,
                                          std::optional<ZoneId> initialFocus);

    [[nodiscard]] ConsoleResult FocusZone(ZoneId zone);
    [[nodiscard]] ConsoleResult DescribeZones() const;

    // Detaches every zone this loaded, destroys the entities a world scene
    // imported, and drops the loaders. Idempotent; safe with nothing loaded.
    void Unload(UnloadedState state = UnloadedState::Captured);

    // Where a level's collision goes. Called once the schedule is known,
    // because physics is a game's choice: a game without it never calls this
    // and the collision a level carried is dropped at unload. The connection
    // lasts across unloads.
    void ConnectCollision(CollisionShapeCache& shapes);

    [[nodiscard]] bool IsLoaded() const;

    // What the last accepted LoadScene or LoadWorld named, until Unload.
    [[nodiscard]] const std::optional<LevelReference>& Loaded() const { return Current; }
    [[nodiscard]] LevelResidency Residency() const;
    [[nodiscard]] bool IsCooked(const LevelReference& level) const;

    // Brings zone state memory up to date with every resident zone and the
    // world scene, as an unload would, without unloading.
    void CaptureState();

    // What a loaded world's world scene is captured under; invalid otherwise.
    [[nodiscard]] ZoneStateScope WorldSceneStateScope() const { return WorldSceneScope; }

    // The zone a loaded scene occupies, or the world's focus zone. Invalid
    // with nothing loaded.
    [[nodiscard]] ZoneId PlayZone() const;

    // Where a run-time entity at `point` belongs: docs/gameplay/inventory.md, "Where a drop lands".
    [[nodiscard]] ZoneId ZoneAt(const Vec3d& point) const;

    // PlayZone for the primary source; invalid when not resident.
    [[nodiscard]] ZoneId FocusZoneOf(FocusSourceId source) const;

    // The loaded world's manifest; null for a single scene or nothing loaded.
    [[nodiscard]] const WorldPartitionManifest* Manifest() const;

private:
    // The source FocusSourceFollowing names for `subject`, when the world's partition holds it.
    [[nodiscard]] std::optional<FocusSourceId> HeldSourceFollowing(EntityId subject) const;
    // How a zone's cooked scene is loaded, with the sidecars it names.
    [[nodiscard]] ZoneSceneRecipe RecipeForScene(std::string assetPath);
    void AttachSceneContent(RuntimeWorld& runtime,
                            RuntimeZoneRecord& zone,
                            const SmapContents& contents,
                            StagedSidecars& staged);
    void PlaceWorldSceneCollision();
    // The cooked directory world manifests are read from: the last mounted root's.
    [[nodiscard]] std::string CookedRoot() const;
    [[nodiscard]] std::string WorldManifestPath(std::string_view worldName) const;

    Engine& Host;
    RuntimeContent& Content;
    Logger& Log;

    // Declaration order is the destruction contract: the loaders go before the
    // partition that drives them.
    std::optional<AssetPreloader> Preloader;
    std::optional<AsyncZoneLoader> ZoneLoader;
    std::optional<WorldPartitionRuntime> Partition;

    // True once a scene load has been accepted, so a second one is refused
    // rather than layered onto the first.
    bool SceneLoaded = false;
    std::optional<LevelReference> Current;
    // Entities a world scene imported into the persistent partition. Recorded
    // because the partition also holds whatever the game spawned there, and
    // unload owns only what it loaded.
    std::vector<EntityId> WorldSceneEntities;
    ZoneStateScope WorldSceneScope;
    struct UnplacedCollision
    {
        SmapCollision Placement;
        std::vector<std::byte> Shape;
    };
    // A world scene's collision, until there is a cache to put it in.
    std::optional<UnplacedCollision> PendingCollision;
    ZoneCollision WorldSceneCollision;
    CollisionShapeCache* PhysicsShapes = nullptr;
};
