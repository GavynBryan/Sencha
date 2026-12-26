#include <zone/AsyncZoneLoader.h>

#include <assets/runtime/AssetPreloader.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/scene/ScenePackageBuild.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeWorld.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/scene/SmapFormat.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneSceneAssets.h>

#include <algorithm>
#include <string>
#include <cassert>
#include <memory>
#include <utility>

AsyncZoneLoader::AsyncZoneLoader(
    AsyncTaskQueue& tasks,
    RuntimeWorld& world,
    const WorldComponentSchema& schema,
    const ComponentSerializerRegistry& serializers,
    SceneSerializationContext& sceneContext,
    RuntimeFrameLoop& runtime)
    : Tasks(tasks)
    , RuntimeWorldState(world)
    , Schema(schema)
    , Serializers(serializers)
    , SceneContext(sceneContext)
    , Runtime(runtime)
    , Log(sceneContext.Logging->GetLogger<AsyncZoneLoader>())
{
}

AsyncTaskHandle AsyncZoneLoader::BeginLoad(
    ZoneId zone,
    BuildFn build,
    ZoneParticipation participation)
{
    return BeginLoad(
        zone,
        std::move(build),
        FinalizeFn{},
        participation);
}

AsyncTaskHandle AsyncZoneLoader::BeginLoad(
    ZoneId zone,
    BuildFn build,
    FinalizeFn finalize,
    ZoneParticipation participation,
    ZoneStateScope stateScope)
{
    assert(zone.IsValid() && "AsyncZoneLoader::BeginLoad: zone id must be valid");
    assert(build && "AsyncZoneLoader::BeginLoad: build callback must not be empty");
    assert(RuntimeWorldState.FindZone(zone) == nullptr
           && "AsyncZoneLoader::BeginLoad: zone is already loaded or importing");
    assert(!IsLoading(zone)
           && "AsyncZoneLoader::BeginLoad: zone load is already in flight");

    const LoadSerial serial = NextSerial++;
    AsyncTaskHandle handle = Tasks.Submit<std::unique_ptr<EntityBuildPackage>>(
        // Work, on a task thread: package-local identity and owned CPU payloads
        // need no synchronization with the live entity world.
        [build = std::move(build)]() mutable {
            auto package = std::make_unique<EntityBuildPackage>();
            build(*package);
            return package;
        },
        // Commit, on the owner thread at the drain point.
        [this, serial, stateScope, zone, participation, finalize = std::move(finalize)](
            std::unique_ptr<EntityBuildPackage> package) mutable {
            if (FindInFlight(serial) != nullptr)
                ImportAndFinalize(stateScope, zone, std::move(package), finalize, participation);
        });

    InFlight.push_back(InFlightLoad{ zone, serial, handle, nullptr });
    return handle;
}

AsyncTaskHandle AsyncZoneLoader::BeginLoadScene(
    ZoneId zone,
    std::string_view sceneAssetPath,
    AssetSystem& assets,
    SceneCache& scenes,
    AssetPreloader& preloader,
    SceneStageFn stageExtra,
    SceneFinalizeFn finalize,
    ZoneParticipation participation,
    ZoneStateScope stateScope)
{
    assert(zone.IsValid() && "AsyncZoneLoader::BeginLoadScene: zone id must be valid");
    assert(RuntimeWorldState.FindZone(zone) == nullptr
           && "AsyncZoneLoader::BeginLoadScene: zone is already loaded or importing");
    assert(!IsLoading(zone)
           && "AsyncZoneLoader::BeginLoadScene: zone load is already in flight");

    const AssetRecord* record = assets.Resolve(sceneAssetPath, AssetType::Scene);
    if (record == nullptr)
    {
        RecordFailure(zone, ZoneLoadStage::Build,
                      "scene '" + std::string(sceneAssetPath)
                          + "' did not resolve to a cooked scene asset");
        return {};
    }

    // Shared rather than unique because the task closures must stay copyable;
    // each phase of the build still runs on exactly the thread its name says.
    auto build = std::make_shared<ScenePackageBuild>(assets, scenes, *record);
    const LoadSerial serial = NextSerial++;
    AsyncTaskHandle handle = Tasks.Submit<int>(
        // Work, on a task thread: file IO, parse, and package build against
        // immutable inputs. `Serializers` sees only const reads; module
        // registration is sealed before zones stream.
        [this, build, stageExtra = std::move(stageExtra)]() {
            build->Build(Serializers);
            if (stageExtra && build->Contents() != nullptr)
                stageExtra(*build->Contents());
            return 0;
        },
        // Commit, on the owner thread at the drain point: residency first,
        // then the ordinary import path.
        [this, serial, stateScope, zone, participation, build, &preloader,
         finalize = std::move(finalize)](int) mutable {
            InFlightLoad* load = FindInFlight(serial);
            if (load == nullptr)
                return;
            if (!build->Settle())
            {
                RemoveInFlight(zone);
                RecordFailure(zone, ZoneLoadStage::Build, build->Error());
                return;
            }

            std::shared_ptr<const SmapContents> contents = build->ContentsShared();
            std::unique_ptr<EntityBuildPackage> package = build->TakePackage();
            // Holds no object: its deleter lets the scene go once the import that
            // carries it is done.
            std::shared_ptr<void> sceneLease(
                nullptr, [build](void*) { build->ReleaseScene(); });

            FinalizeFn wrapped;
            if (finalize)
                wrapped = [finalize = std::move(finalize), contents](
                              RuntimeWorld& world, RuntimeZoneRecord& zoneRecord) {
                    return finalize(world, zoneRecord, *contents);
                };

            // Held here too: the import forgets the load.
            const std::shared_ptr<AssetPreload> dependencies =
                preloader.BeginSceneDependencies(contents->Dependencies);
            load->Assets = dependencies;
            ImportOnceLoaded(stateScope, zone, std::move(package), std::move(wrapped),
                             participation, *dependencies, std::move(sceneLease));
        });

    InFlight.push_back(InFlightLoad{ zone, serial, handle, nullptr });
    return handle;
}

void AsyncZoneLoader::ImportOnceLoaded(
    ZoneStateScope stateScope,
    ZoneId zone,
    std::unique_ptr<EntityBuildPackage> package,
    FinalizeFn finalize,
    ZoneParticipation participation,
    AssetPreload& assets,
    std::shared_ptr<void> sceneLease)
{
    // std::function copies what it holds, so the package it carries is shared.
    auto deferredPackage =
        std::make_shared<std::unique_ptr<EntityBuildPackage>>(std::move(package));
    assets.SetOnComplete(
        [this, stateScope, zone, participation, deferredPackage,
         finalize = std::move(finalize), &assets,
         sceneLease = std::move(sceneLease)]() mutable {
            ImportAndFinalize(stateScope, zone, std::move(*deferredPackage), finalize, participation);
            std::vector<AssetLease> held = assets.TakeHeld();
            if (RuntimeZoneRecord* record = RuntimeWorldState.FindZone(zone))
                record->Resources.Add<ZoneSceneAssets>(std::move(held));
        });
}

void AsyncZoneLoader::ImportAndFinalize(
    ZoneStateScope stateScope,
    ZoneId zone,
    std::unique_ptr<EntityBuildPackage> package,
    FinalizeFn& finalize,
    ZoneParticipation participation)
{
    RemoveInFlight(zone);

    ZoneImportError importError;
    if (package == nullptr
        || !ImportZonePackageHidden(
            RuntimeWorldState,
            Schema,
            zone,
            *package,
            Serializers,
            SceneContext,
            &importError,
            stateScope))
    {
        RecordFailure(
            zone,
            ZoneLoadStage::Import,
            package == nullptr ? "package was not produced"
                               : std::move(importError.Message));
        return;
    }

    RuntimeZoneRecord* record = RuntimeWorldState.FindZone(zone);
    assert(record != nullptr
           && record->State == RuntimeZoneLoadState::Importing);

    if (finalize && !finalize(RuntimeWorldState, *record))
    {
        (void)RuntimeWorldState.CancelZoneImport(zone);
        RecordFailure(
            zone,
            ZoneLoadStage::Finalize,
            "finalize declined publication");
        return;
    }

    if (!RuntimeWorldState.PublishZone(zone, participation))
    {
        (void)RuntimeWorldState.CancelZoneImport(zone);
        RecordFailure(
            zone,
            ZoneLoadStage::Publish,
            "publication rejected the imported partition");
        return;
    }

    // A zone that loads after a previous refusal is healthy again; leaving the
    // record would suppress every future reload of a working zone.
    (void)ClearFailure(zone);

    // Dormant preload is the genre-critical seamless path. Activation later is
    // the game's participation decision; only immediately participating loads
    // invalidate presentation history.
    if (participation.Any())
        Runtime.MarkTemporalDiscontinuity(TemporalDiscontinuityReason::ZoneLoad);
}

bool AsyncZoneLoader::IsLoading(ZoneId zone) const
{
    return std::any_of(
        InFlight.begin(),
        InFlight.end(),
        [zone](const InFlightLoad& load) { return load.Zone == zone; });
}

AsyncTaskHandle AsyncZoneLoader::RequestDestroy(ZoneId zone)
{
    return Tasks.Submit<int>(
        [] { return 0; },
        [this, zone](int) {
            if (RuntimeWorldState.RequestDetach(zone))
                RuntimeWorldState.FlushLifecycleRequests();
        });
}

bool AsyncZoneLoader::CancelLoad(ZoneId zone)
{
    auto it = std::find_if(
        InFlight.begin(),
        InFlight.end(),
        [zone](const InFlightLoad& load) { return load.Zone == zone; });
    if (it == InFlight.end())
        return false;

    // A build already running is not stopped: its commit finds no load and drops
    // it. After that commit only the preload is left to cancel.
    (void)Tasks.Cancel(it->Handle);
    if (it->Assets)
        it->Assets->Cancel();
    InFlight.erase(it);
    return true;
}

void AsyncZoneLoader::RecordFailure(
    ZoneId zone,
    ZoneLoadStage stage,
    std::string message)
{
    for (ZoneLoadFailure& existing : Failures_)
    {
        if (existing.Zone != zone)
            continue;
        existing.Stage = stage;
        existing.Message = std::move(message);
        return;
    }

    Log.Error(
        "zone {:016x} failed to load at {}: {}",
        zone.Value,
        ZoneLoadStageName(stage),
        message);
    Failures_.push_back(
        ZoneLoadFailure{ zone, stage, std::move(message) });
}

const ZoneLoadFailure* AsyncZoneLoader::FindFailure(ZoneId zone) const
{
    for (const ZoneLoadFailure& failure : Failures_)
        if (failure.Zone == zone)
            return &failure;
    return nullptr;
}

bool AsyncZoneLoader::ClearFailure(ZoneId zone)
{
    const std::size_t erased = std::erase_if(
        Failures_,
        [zone](const ZoneLoadFailure& failure) { return failure.Zone == zone; });
    return erased > 0;
}

AsyncZoneLoader::InFlightLoad* AsyncZoneLoader::FindInFlight(LoadSerial serial)
{
    const auto found = std::ranges::find(InFlight, serial, &InFlightLoad::Serial);
    return found != InFlight.end() ? &*found : nullptr;
}

void AsyncZoneLoader::RemoveInFlight(ZoneId zone)
{
    std::erase_if(
        InFlight,
        [zone](const InFlightLoad& load) { return load.Zone == zone; });
}
