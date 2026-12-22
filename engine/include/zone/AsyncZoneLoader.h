#pragma once

#include <core/logging/Logger.h>
#include <jobs/AsyncTaskQueue.h>
#include <zone/ZoneId.h>
#include <zone/ZoneLoadFailure.h>
#include <world/build/EntityBuildPackage.h>
#include <zone/ZoneParticipation.h>
#include <zone/ZoneStateScope.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

class AssetPreload;
class AssetPreloader;
class AssetSystem;
class SceneCache;
class ComponentSerializerRegistry;
class RuntimeFrameLoop;
class RuntimeWorld;
struct RuntimeZoneRecord;
struct SceneSerializationContext;
struct SmapContents;
class WorldComponentSchema;

//=============================================================================
// AsyncZoneLoader
//
// Loads zones without blocking the frame. BeginLoad submits an async task whose
// work stage builds detached plain CPU package data. The commit stage imports
// that package into a hidden RuntimeWorld partition, runs the owner-thread
// finalize callback, and publishes the zone atomically at the drain point.
//
// Build callbacks must not touch live Worlds, caches, services, or backend
// objects. Finalize runs while the imported partition is still hidden and
// returns false to cancel the whole import before publication.
//=============================================================================
class AsyncZoneLoader
{
public:
    using BuildFn = std::function<void(EntityBuildPackage&)>;
    using FinalizeFn =
        std::function<bool(RuntimeWorld&, RuntimeZoneRecord&)>;

    AsyncZoneLoader(
        AsyncTaskQueue& tasks,
        RuntimeWorld& world,
        const WorldComponentSchema& schema,
        const ComponentSerializerRegistry& serializers,
        SceneSerializationContext& sceneContext,
        RuntimeFrameLoop& runtime);

    // Starts loading. The zone must be valid, not loaded/importing, and not in
    // flight. The package is born with the requested ZoneId.
    AsyncTaskHandle BeginLoad(
        ZoneId zone,
        BuildFn build,
        ZoneParticipation participation = {});

    AsyncTaskHandle BeginLoad(
        ZoneId zone,
        BuildFn build,
        FinalizeFn finalize,
        ZoneParticipation participation = {});

    // Asset-gated variant. If package preparation finishes first, publication
    // remains deferred until the preload completes. A failed/cancelled preload
    // counts as complete; owner-thread decoding may use synchronous fallback.
    AsyncTaskHandle BeginLoad(
        ZoneId zone,
        BuildFn build,
        FinalizeFn finalize,
        ZoneParticipation participation,
        std::shared_ptr<AssetPreload> assets,
        ZoneStateScope stateScope = {});

    // Extra task-thread work beside a scene parse (reading the zone's
    // sidecars), handed the parsed contents. Same restrictions as BuildFn.
    using SceneStageFn = std::function<void(const SmapContents&)>;
    // Owner-thread finalize with the scene's contents in hand; otherwise
    // FinalizeFn's contract.
    using SceneFinalizeFn =
        std::function<bool(RuntimeWorld&, RuntimeZoneRecord&, const SmapContents&)>;

    // The cooked-scene load: resolves `sceneAssetPath` through the asset
    // front door, stages and parses the .smap on the task thread -- or skips
    // both when the scene is already resident in the scene cache -- builds
    // the package there, commits residency at the drain, warms the scene's
    // dependencies through `preloader`, imports, and publishes. `preloader`
    // must outlive the load. The scene reference is scaffolding, released once
    // publication settles either way; a pinned scene is its own consumer's
    // lease. Returns an invalid handle (with the failure recorded) when the
    // path does not resolve to a scene.
    AsyncTaskHandle BeginLoadScene(
        ZoneId zone,
        std::string_view sceneAssetPath,
        AssetSystem& assets,
        SceneCache& scenes,
        AssetPreloader& preloader,
        SceneStageFn stageExtra,
        SceneFinalizeFn finalize,
        ZoneParticipation participation,
        ZoneStateScope stateScope = {});

    [[nodiscard]] bool IsLoading(ZoneId zone) const;

    // Drops a load wherever it has got to, so the zone may be loaded again at
    // once; work already on a task thread finishes and is discarded. False when
    // the zone is not loading.
    bool CancelLoad(ZoneId zone);

    // Requests final detach at the next commit drain. Destruction itself occurs
    // after the explicit residency visit, not inside this callback.
    AsyncTaskHandle RequestDestroy(ZoneId zone);

    // Loads that refused, newest last, one entry per zone. A caller that reissues
    // purely from demand would retry a broken zone every frame, so the streaming
    // policy consults these and diagnostics report them.
    [[nodiscard]] std::span<const ZoneLoadFailure> Failures() const
    {
        return { Failures_.data(), Failures_.size() };
    }
    [[nodiscard]] const ZoneLoadFailure* FindFailure(ZoneId zone) const;
    // True when the record existed. Call after the zone's content changes, so a
    // recook recovers without restarting the process.
    bool ClearFailure(ZoneId zone);
    void ClearFailures() { Failures_.clear(); }

private:
    // Tells a load from a later one of the same zone.
    using LoadSerial = std::uint64_t;

    struct InFlightLoad
    {
        ZoneId Zone;
        LoadSerial Serial = 0;
        AsyncTaskHandle Handle;
        std::shared_ptr<AssetPreload> Assets;
    };

    // Null once the load was cancelled.
    [[nodiscard]] InFlightLoad* FindInFlight(LoadSerial serial);
    void RemoveInFlight(ZoneId zone);
    // Imports now, or parks the import on the preload's completion. `keepAlive`
    // rides along so a caller-held reference (the scene lease) survives a
    // deferred import and releases on the owner thread after it settles.
    void CommitOrDefer(
        ZoneStateScope stateScope,
        ZoneId zone,
        std::unique_ptr<EntityBuildPackage> package,
        FinalizeFn finalize,
        ZoneParticipation participation,
        std::shared_ptr<AssetPreload> assets,
        std::shared_ptr<void> keepAlive = nullptr);
    void ImportAndFinalize(
        ZoneStateScope stateScope,
        ZoneId zone,
        std::unique_ptr<EntityBuildPackage> package,
        FinalizeFn& finalize,
        ZoneParticipation participation,
        const std::shared_ptr<AssetPreload>& assets);
    // Coalesces to one record per zone and logs once per recorded failure, not
    // once per attempt.
    void RecordFailure(ZoneId zone, ZoneLoadStage stage, std::string message);

    AsyncTaskQueue& Tasks;
    RuntimeWorld& RuntimeWorldState;
    const WorldComponentSchema& Schema;
    const ComponentSerializerRegistry& Serializers;
    SceneSerializationContext& SceneContext;
    RuntimeFrameLoop& Runtime;
    Logger& Log;
    std::vector<InFlightLoad> InFlight;
    LoadSerial NextSerial = 1;
    std::vector<ZoneLoadFailure> Failures_;
};
