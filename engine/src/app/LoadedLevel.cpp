#include <app/LoadedLevel.h>

#include "DecodedAsset.h"

#include <physics/SensorOverlaps.h>

#include <app/DefaultRenderPipeline.h>
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <app/RuntimeContent.h>
#include <app/SessionParticipantProjection.h>
#include <app/StagedSidecars.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetLease.h>
#include <core/assets/AssetRegistry.h>
#include <core/config/EngineConfig.h>
#include <core/logging/Logger.h>
#include <navigation/ZoneNavigation.h>
#include <ecs/World.h>
#include <render/ProbeVolumeSet.h>
#include <render/ZonePresentation.h>
#include <runtime/spawn/SceneSpawnOverlay.h>
#include <spatial/acoustic/ZoneAcoustics.h>
#include <world/RuntimeWorld.h>
#include <world/build/EntityBuildPackage.h>
#include <world/held/HeldRecords.h>
#include <zone/CookedWorldFile.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZonePlacement.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>
#include <world/identity/PersistentEntityIndex.h>

#include <functional>
#include <memory>
#include <span>
#include <utility>

namespace
{
[[nodiscard]] ZoneStateScope StateScopeOf(RuntimeWorld& runtime, const LevelReference& level, ZoneId zone)
{
    ZoneStateStore* store = runtime.Entities().TryGetResource<ZoneStateStore>();
    return store != nullptr ? store->Scope(level, zone) : ZoneStateScope{};
}

// What a world scene's capture reads: what it imported, and the authored entities other zones authored that
// it holds, carried into the persistent partition (docs/zone/membership.md, "Saves").
[[nodiscard]] std::vector<EntityId> WorldSceneHeld(const World& world, ZoneStateScope scope,
                                                   std::span<const EntityId> imported)
{
    std::vector<EntityId> held(imported.begin(), imported.end());
    const ZoneStateStore* store = world.TryGetResource<ZoneStateStore>();
    const PersistentEntityIndex* identities = world.TryGetResource<PersistentEntityIndex>();
    if (store == nullptr || identities == nullptr || !scope.IsValid())
        return held;
    for (const PersistentEntityId member : store->MovedMembersOf(scope))
        if (const EntityId entity = identities->TryResolve(member); world.IsAlive(entity))
            held.push_back(entity);
    return held;
}
} // namespace

LoadedLevel::LoadedLevel(Engine& engine, RuntimeContent& content, Logger& log)
    : Host(engine)
    , Content(content)
    , Log(log)
    , Preloader(engine.Logging(), content.Assets().Registry, content.Assets().Assets, engine.Tasks())
    , ZoneLoader(engine.Tasks(), engine.World(), engine.RuntimeComponents(), engine.SceneSerializers(),
                 content.SceneContext(), engine.Runtime())
{
    const auto partitionOf = [this](ZoneId zone) -> std::optional<StoragePartitionId> {
        const RuntimeZoneRecord* record = zone.IsValid() ? Host.World().FindZone(zone) : nullptr;
        return record != nullptr ? std::optional<StoragePartitionId>(record->Partition) : std::nullopt;
    };
    engine.World().Entities().SetResource(ZoneStateSerialization{
        .Serializers = &engine.SceneSerializers(),
        .Context = &content.SceneContext(),
        .SourcePackage = [this](AssetId source) {
            RuntimeAssets& assets = Content.Assets();
            return SpawnSourcePackage(assets.Assets, assets.Scenes, Host.SceneSerializers(), source);
        },
    });
    engine.World().Entities().SetResource(ZonePlacement{
        .PartitionAt = [this, partitionOf](const Vec3d& point) { return partitionOf(ZoneAt(point)); },
        .PartitionOfFocusFollowing =
            [this, partitionOf](EntityId subject) -> std::optional<StoragePartitionId> {
            const std::optional<FocusSourceId> source =
                FocusSourceFollowing(std::as_const(Host.World().Entities()), subject);
            return source.has_value() ? partitionOf(FocusZoneOf(*source)) : std::nullopt;
        },
        .RelocateFocusFollowing =
            [this](EntityId subject, const Vec3d& position) {
                if (!Partition.has_value())
                    return;
                if (const std::optional<FocusSourceId> source =
                        FocusSourceFollowing(std::as_const(Host.World().Entities()), subject))
                    Partition->RelocateFocus(*source, position);
            },
        .SourceFollowing = [this](EntityId subject) { return HeldSourceFollowing(subject); },
        .FocusSubjects =
            [this](std::vector<EntityId>& out) {
                FocusFollowedEntities(std::as_const(Host.World().Entities()), out);
                std::erase_if(out, [this](EntityId subject) { return !HeldSourceFollowing(subject).has_value(); });
            },
        .ZoneHeldIn = [this](StoragePartitionId partition) -> const ZoneHeader* {
            const RuntimeZoneRecord* record = Host.World().FindPartition(partition);
            return record != nullptr && Partition.has_value() ? Partition->FindZone(record->Id) : nullptr;
        },
        .Topology = [this]() -> const WorldPartitionRuntime* {
            return Partition.has_value() && Partition->HasManifest() ? &*Partition : nullptr;
        },
    });
}

LoadedLevel::~LoadedLevel()
{
    Host.World().Entities().SetResource(ZonePlacement{});
    Host.World().Entities().SetResource(ZoneStateSerialization{});
}

bool LoadedLevel::IsLoaded() const
{
    return SceneLoaded || (Partition.has_value() && Partition->HasManifest());
}

const WorldPartitionManifest* LoadedLevel::Manifest() const
{
    return Partition.has_value() && Partition->HasManifest() ? &Partition->Manifest() : nullptr;
}

LevelResidency LoadedLevel::Residency() const
{
    if (!Current.has_value())
        return LevelResidency::Unloaded;
    const ZoneId zone = PlayZone();
    const RuntimeZoneRecord* record = zone.IsValid() ? Host.World().FindZone(zone) : nullptr;
    if (record != nullptr && record->State == RuntimeZoneLoadState::Resident)
        return LevelResidency::Resident;
    if (SceneLoaded && record == nullptr && !ZoneLoader.IsLoading(kSceneLevelZone))
        return LevelResidency::Failed;
    return LevelResidency::Loading;
}

void LoadedLevel::SettleMissingOccupants()
{
    if (!Host.LevelChanges().UnderWay() && !ZoneLoader.IsLoadingAny())
        SeedOccupantsThatLeft(Host.World().Entities());
}

bool LoadedLevel::IsCooked(const LevelReference& level) const
{
    const AssetRef cooked = CookedAssetOf(level);
    return Content.Assets().Assets.Resolve(cooked.Path, cooked.Type) != nullptr;
}

void LoadedLevel::CaptureState()
{
    RuntimeWorld& runtime = Host.World();
    const auto capture = [&](ZoneId zone) {
        if (const RuntimeZoneRecord* record = runtime.FindZone(zone);
            record != nullptr && record->State == RuntimeZoneLoadState::Resident)
            CaptureZoneState(runtime.Entities(), record->StateScope,
                             IdentifiedEntitiesIn(runtime.Entities(), record->Partition), ZoneCapture::Live);
    };
    if (SceneLoaded)
        capture(kSceneLevelZone);
    if (Partition.has_value() && Partition->HasManifest())
        for (const ZoneHeader& header : Partition->Manifest().Zones)
            capture(header.Id);
    if (WorldSceneScope.IsValid())
        CaptureZoneState(runtime.Entities(), WorldSceneScope,
                         WorldSceneHeld(runtime.Entities(), WorldSceneScope, WorldSceneEntities), ZoneCapture::Live);
}

ZoneId LoadedLevel::ZoneAt(const Vec3d& point) const
{
    const RuntimeWorld& runtime = Host.World();
    const auto resident = [&](ZoneId zone) {
        const RuntimeZoneRecord* record = zone.IsValid() ? runtime.FindZone(zone) : nullptr;
        return record != nullptr && record->State == RuntimeZoneLoadState::Resident;
    };
    if (SceneLoaded)
        return resident(kSceneLevelZone) ? kSceneLevelZone : ZoneId{};
    if (!Partition.has_value() || !Partition->HasManifest())
        return ZoneId{};
    if (const ZoneHeader* innermost = InnermostZoneAt(Partition->Manifest(), point,
                                                      [&](const ZoneHeader& header) { return resident(header.Id); }))
        return innermost->Id;
    const ZoneId focus = Partition->FocusZone();
    return resident(focus) ? focus : ZoneId{};
}

std::optional<FocusSourceId> LoadedLevel::HeldSourceFollowing(EntityId subject) const
{
    const std::optional<FocusSourceId> source = FocusSourceFollowing(std::as_const(Host.World().Entities()), subject);
    if (!source.has_value() || !Partition.has_value() || !Partition->HasManifest()
        || !Partition->FocusZone(*source).IsValid())
        return std::nullopt;
    return source;
}

ZoneId LoadedLevel::FocusZoneOf(FocusSourceId source) const
{
    const ZoneId zone = source == kPrimaryFocusSource                        ? PlayZone()
                      : Partition.has_value() && Partition->HasManifest() ? Partition->FocusZone(source)
                                                                          : ZoneId{};
    const RuntimeZoneRecord* record = zone.IsValid() ? Host.World().FindZone(zone) : nullptr;
    return record != nullptr && record->State == RuntimeZoneLoadState::Resident ? zone : ZoneId{};
}

ZoneId LoadedLevel::PlayZone() const
{
    if (SceneLoaded)
        return kSceneLevelZone;
    if (Partition.has_value() && Partition->HasManifest())
        return Partition->FocusZone();
    return ZoneId{};
}

void LoadedLevel::ConnectCollision(CollisionShapeCache& shapes)
{
    PhysicsShapes = &shapes;
    PlaceWorldSceneCollision();
}

void LoadedLevel::PlaceWorldSceneCollision()
{
    if (PhysicsShapes == nullptr || !PendingCollision.has_value())
        return;
    WorldSceneCollision = AttachZoneCollision(Host.World().Entities(), *PhysicsShapes, PendingCollision->Placement,
                                              PendingCollision->Shape, Log, PersistentStoragePartition);
    PendingCollision.reset();
}

std::function<StagedSidecars(const SmapSidecars&)> LoadedLevel::SidecarStage() const
{
    return [catalog = Content.Assets().Assets.CatalogSnapshot(),
            lightsWithProbes = Host.TryGraphics() != nullptr](const SmapSidecars& named) {
        SmapSidecars used = named;
        if (!lightsWithProbes)
            used.Probes.reset();
        return StageSidecars(used, *catalog);
    };
}

ZoneSceneRecipe LoadedLevel::RecipeForScene(const AssetRef& scene)
{
    RuntimeAssets& assets = Content.Assets();
    auto staged = std::make_shared<StagedSidecars>();
    return ZoneSceneRecipe{
        .AssetPath = std::string(assets.Assets.ResolveRefPath(scene.Id, scene.Path, scene.Type)),
        .Assets = assets.Assets,
        .Scenes = assets.Scenes,
        .Preloader = Preloader,
        .StageExtra = [staged, stage = SidecarStage()](
                          const SmapContents& contents) { *staged = stage(contents.Sidecars); },
        .Finalize =
            [this, staged](RuntimeWorld& runtime, RuntimeZoneRecord& zone, const SmapContents& contents) {
                AttachSceneContent(runtime, zone, contents, *staged);
                return true;
            },
    };
}

// Attached while the zone is still hidden. A zone whose sidecar could not be used loads without it.
void LoadedLevel::AttachSceneContent(RuntimeWorld& runtime,
                                     RuntimeZoneRecord& zone,
                                     const SmapContents& contents,
                                     StagedSidecars& staged)
{
    for (const std::string& fault : staged.Faults)
        Log.Error("level: zone {:016x}: {}", zone.Id.Value, fault);
    if (PhysicsShapes != nullptr && staged.CollisionShape.has_value())
    {
        ZoneCollision collision = AttachZoneCollision(runtime.Entities(), *PhysicsShapes, *contents.Sidecars.Collision,
                                                      *staged.CollisionShape, Log, zone.Partition);
        zone.Resources.Add<CollisionShapeLease>(std::move(collision.Shape));
    }
    if (DefaultRenderPipeline* pipeline = Host.GetRenderPipeline(); pipeline != nullptr && staged.Probes.has_value())
        AttachZoneProbes(pipeline->GetProbeVolumes(), zone, *staged.Probes);
    AttachZonePresentation(zone, contents.Presentation);
    if (staged.Acoustics.has_value())
        AttachZoneAcoustics(runtime, zone, std::move(*staged.Acoustics),
                            Partition.has_value() ? Partition->DocksFrom(zone.Id) : std::span<const DockEndpoint>{});
    if (staged.Navigation.has_value())
    {
        const ZoneNavigation* navigation =
            AttachZoneNavigation(runtime, zone, std::move(*staged.Navigation));
        if (navigation == nullptr)
            Log.Warn("level: zone {:016x} navigation has no loadable profile", zone.Id.Value);
        else
            for (const std::string& diagnostic : navigation->Diagnostics())
                Log.Warn("level: zone {:016x}: {}", zone.Id.Value, diagnostic);
    }
}

ConsoleResult LoadedLevel::LoadScene(std::string_view mapName)
{
    ConsoleResult result;

    if (Partition && Partition->HasManifest())
    {
        result.Error("a partitioned world is already loaded");
        return result;
    }
    if (Host.World().FindZone(kSceneLevelZone) != nullptr
        || ZoneLoader.IsLoading(kSceneLevelZone))
    {
        result.Error("a map is already loaded or loading");
        return result;
    }

    const LevelReference level{ .Kind = LevelKind::Scene, .Name = std::string(mapName) };
    const AssetRef cooked = CookedAssetOf(level);
    if (!IsCooked(level))
    {
        result.Error("no cooked map at '" + cooked.Path + "'; cook the level first");
        return result;
    }

    // The last level's failure is not this one's, and would keep this one's out of the log.
    (void)ZoneLoader.ClearFailure(kSceneLevelZone);
    ZoneSceneRecipe recipe = RecipeForScene(cooked);
    const AsyncTaskHandle load = ZoneLoader.BeginLoadScene(
        kSceneLevelZone,
        recipe.AssetPath,
        recipe.Assets,
        recipe.Scenes,
        recipe.Preloader,
        std::move(recipe.StageExtra),
        std::move(recipe.Finalize),
        ZoneParticipation{
            .Visible = true,
            .Physics = true,
            .Logic = true,
            .Audio = true,
        },
        StateScopeOf(Host.World(), level, kSceneLevelZone));
    if (!load.IsValid())
    {
        result.Error("map load refused; see zone load failures");
        return result;
    }

    SceneLoaded = true;
    Current = level;
    result.Info("loading map '" + std::string(mapName) + "'");
    return result;
}

// Synchronous through the front door: the world scene loads once at world start, so the async lane buys
// nothing here, and residency means a later spawn of the same scene shares the parse.
bool LoadedLevel::LoadWorldScene(const LevelReference& level, const AssetRef& scene, std::string& error)
{
    RuntimeAssets& assets = Content.Assets();
    // The imported entities are the product; the parse is let go of on every path out of here.
    const AssetLease lease =
        assets.Assets.LoadLease(assets.Assets.ResolveRefPath(scene.Id, scene.Path, scene.Type), scene.Type);
    if (!lease.IsValid())
    {
        error = "world scene '" + scene.Path + "' failed to load";
        return false;
    }
    const SmapContents* contents = assets.Scenes.Get(SceneHandle::FromToken(lease.OpaqueToken()));

    EntityBuildPackage package;
    SmapError buildError;
    if (!BuildEntityPackageFromSmap(*contents, Host.SceneSerializers(), package, &buildError))
    {
        error = "world scene load error: " + buildError.Message;
        return false;
    }

    WorldSceneScope = StateScopeOf(Host.World(), level, kWorldSceneZone);
    Host.World().SetPersistentStateScope(WorldSceneScope);
    ZoneImportError importError;
    if (!ImportPackageIntoPartition(
            Host.World().Entities(),
            Host.RuntimeComponents(),
            package,
            PersistentStoragePartition,
            WorldSceneScope,
            Host.SceneSerializers(),
            Content.SceneContext(),
            &importError,
            &WorldSceneEntities))
    {
        WorldSceneEntities.clear();
        WorldSceneScope = {};
        Host.World().SetPersistentStateScope({});
        error = "world scene import error: " + importError.Message;
        return false;
    }
    WorldSceneAssets = LoadSceneDependencies(assets.Assets, contents->Dependencies);
    AttachWorldSceneSidecars(contents->Sidecars);
    return true;
}

void LoadedLevel::AttachWorldSceneSidecars(const SmapSidecars& sidecars)
{
    StagedSidecars staged = SidecarStage()(sidecars);
    for (const std::string& fault : staged.Faults)
        Log.Error("level: world scene: {}", fault);
    if (staged.CollisionShape.has_value())
        PendingCollision = UnplacedCollision{ *sidecars.Collision, std::move(*staged.CollisionShape) };
    PlaceWorldSceneCollision();
    if (DefaultRenderPipeline* pipeline = Host.GetRenderPipeline(); pipeline != nullptr && staged.Probes.has_value())
    {
        ProbeVolumeSet& probes = pipeline->GetProbeVolumes();
        probes.AddVolumes(PersistentStoragePartition, *staged.Probes);
        WorldSceneProbes = std::make_unique<PartitionProbeResidency>(probes, PersistentStoragePartition);
    }
}

ConsoleResult LoadedLevel::LoadWorld(std::string_view worldName,
                                     std::optional<ZoneId> initialFocus)
{
    ConsoleResult result;

    if (SceneLoaded || ZoneLoader.IsLoading(kSceneLevelZone))
    {
        result.Error("a map is already loaded or loading");
        return result;
    }
    if (Partition && Partition->HasManifest())
    {
        result.Error("a world is already loaded");
        return result;
    }

    const LevelReference level{ .Kind = LevelKind::World, .Name = std::string(worldName) };
    const AssetRef cooked = CookedAssetOf(level);
    if (!IsCooked(level))
    {
        result.Error("no cooked world at '" + cooked.Path + "'; cook the world first");
        return result;
    }

    std::string fault;
    std::optional<WorldPartitionManifest> manifest = ReadDecodedAsset(
        cooked, *Content.Assets().Assets.CatalogSnapshot(), DecodeCookedWorld, fault);
    if (!manifest)
    {
        result.Error("world " + fault);
        return result;
    }

    const EngineRuntimeConfig& runtimeConfig = Host.Config().Runtime;

    Partition.emplace(
        [this, level](const ZoneHeader& header)
        {
            ZoneLoadRecipe recipe;
            recipe.Scene.emplace(RecipeForScene(header.CookedSceneRef));
            recipe.StateScope = StateScopeOf(Host.World(), level, header.Id);
            return recipe;
        },
        WorldPartitionStreamingConfig{
            .HopCount = runtimeConfig.StreamingHopCount,
            .LingerSeconds = runtimeConfig.StreamingLingerSeconds,
            .ResidentZoneCap = runtimeConfig.StreamingResidentZoneCap,
            .NeighborVisible = runtimeConfig.StreamingNeighborVisible,
            .NeighborPhysics = runtimeConfig.StreamingNeighborPhysics,
            .NeighborLogicHops = runtimeConfig.StreamingNeighborLogicHops,
            .Radius = runtimeConfig.StreamingRadius,
        });

    std::string loadError;
    if (!Partition->LoadManifest(std::move(*manifest), &loadError))
    {
        Partition.reset();
        result.Error("world refused: " + loadError);
        return result;
    }
    const AssetRef& worldScene = Partition->Manifest().CookedWorldSceneRef;
    if (std::string sceneError; worldScene.IsValid() && !LoadWorldScene(level, worldScene, sceneError))
    {
        Partition.reset();
        result.Error(sceneError);
        return result;
    }

    const auto zoneExists = [&](ZoneId zone)
    {
        for (const ZoneHeader& header : Partition->Manifest().Zones)
            if (header.Id == zone)
                return true;
        return false;
    };
    ZoneId focus = initialFocus.value_or(ZoneId{});
    if (!focus.IsValid() || !zoneExists(focus))
        focus = Partition->Manifest().StartZone;
    if (focus.IsValid() && zoneExists(focus))
        Partition->SetFocus(focus);

    // Handed over once. From here the engine keeps the world loaded around
    // whoever this machine drives and, in a session, around every connected
    // player -- and offers each peer only its own neighbourhood.
    Host.SetWorldStreaming(&*Partition, &ZoneLoader);
    Current = level;

    result.Info("loading world '" + std::string(worldName) + "'");
    return result;
}

ConsoleResult LoadedLevel::FocusZone(ZoneId zone)
{
    ConsoleResult result;
    if (!Partition || !Partition->HasManifest())
    {
        result.Error("no world loaded (use `world <name>`)");
        return result;
    }

    for (const ZoneHeader& header : Partition->Manifest().Zones)
    {
        if (header.Id == zone)
        {
            Partition->SetFocus(zone);
            result.Info("focus zone " + ZoneIdToString(zone));
            return result;
        }
    }
    result.Error("zone " + ZoneIdToString(zone)
                 + " is not in the loaded world");
    return result;
}

ConsoleResult LoadedLevel::DescribeZones() const
{
    ConsoleResult result;
    if (!Partition || !Partition->HasManifest())
    {
        result.Info("no world loaded (use `world <name>`)");
        return result;
    }

    RuntimeWorld& runtime = Host.World();
    const auto zoneName = [&](ZoneId zone)
    {
        for (const ZoneHeader& header : Partition->Manifest().Zones)
            if (header.Id == zone)
                return header.Name;
        return ZoneIdToString(zone);
    };

    result.Info("focus: " + zoneName(Partition->FocusZone()));
    for (const ZoneDemandRecord& record : Partition->DemandRecords())
    {
        const std::string sources = DescribeZoneDemandReasons(record);

        std::string state = "unloaded";
        if (const RuntimeZoneRecord* zone = runtime.FindZone(record.Zone))
        {
            if (zone->State == RuntimeZoneLoadState::Importing)
                state = "loading";
            else
                state = zone->Participation.Any() ? "live" : "dormant";
        }
        else if (ZoneLoader.IsLoading(record.Zone))
        {
            state = "loading";
        }

        result.Info("  " + zoneName(record.Zone) + ": " + sources + ", " + state);
    }
    return result;
}

void LoadedLevel::Unload(UnloadedState state)
{
    RuntimeWorld& runtime = Host.World();
    const bool captured = state == UnloadedState::Captured;

    (void)ZoneLoader.CancelLoad(kSceneLevelZone);
    if (Partition && Partition->HasManifest())
        for (const ZoneHeader& zone : Partition->Manifest().Zones)
            (void)ZoneLoader.CancelLoad(zone.Id);

    const auto detach = [&](ZoneId zone) {
        if (RuntimeZoneRecord* record = runtime.FindZone(zone))
        {
            record->CapturedAtDetach = captured;
            (void)runtime.RequestDetach(zone);
        }
    };
    detach(kSceneLevelZone);
    if (Partition && Partition->HasManifest())
    {
        // Before the detach, so a holder sees its lease gone rather than its zone.
        for (const ZoneHeader& zone : Partition->Manifest().Zones)
        {
            (void)Partition->InvalidateParticipationLeases(zone.Id);
            detach(zone.Id);
        }
    }
    runtime.FlushLifecycleRequests();

    // The detaches above are published like any other residency change, so a
    // game's zone-residency systems see their content leaving rather than
    // finding it gone.
    const std::span<const ZoneResidencyChange> changes =
        runtime.BeginResidencyProcessing();
    ZoneResidencyContext residency{
        .Config = Host.Config(),
        .Entities = runtime.Entities(),
        .Changes = changes,
    };
    Host.Schedule().RunZoneResidency(residency);
    runtime.FinalizeResidencyProcessing();

    ParkHeldRecords(runtime.Entities(), WorldSceneScope, WorldSceneEntities);
    if (captured)
        CaptureZoneState(runtime.Entities(), WorldSceneScope,
                         WorldSceneHeld(runtime.Entities(), WorldSceneScope, WorldSceneEntities), ZoneCapture::Detach);
    // Only what a world scene imported. The persistent partition also holds
    // whatever the game put there, and this owns none of that.
    {
        const PersistentEntityIndex::Leaving leaving(runtime.Entities().TryGetResource<PersistentEntityIndex>());
        for (EntityId entity : WorldSceneEntities)
            if (runtime.Entities().IsAlive(entity))
                runtime.Entities().DestroyEntity(entity);
    }
    WorldSceneEntities.clear();
    WorldSceneAssets.clear();
    if (runtime.Entities().IsAlive(WorldSceneCollision.Collider))
        runtime.Entities().DestroyEntity(WorldSceneCollision.Collider);
    WorldSceneCollision = {};
    WorldSceneProbes.reset();
    WorldSceneScope = {};
    runtime.SetPersistentStateScope({});
    if (SensorOverlaps* overlaps = runtime.Entities().TryGetResource<SensorOverlaps>())
        overlaps->ForgetAwaitedIf([](const SensorSeed&) { return true; });

    // Before the runtime it points at goes.
    Host.SetWorldStreaming(nullptr, nullptr);
    Partition.reset();
    ZoneLoader.ClearFailures();
    PendingCollision.reset();
    SceneLoaded = false;
    Current.reset();
}
