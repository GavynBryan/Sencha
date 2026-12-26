#pragma once

// One zone, its memory and the spawn service over cooked scenes, for tests of what a zone gains while it is loaded.

#include "CapturedLog.h"
#include "SmapSceneFixture.h"

#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <assets/scene/SceneAssetLoader.h>
#include <assets/scene/SceneCache.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/Serialize.h>
#include <ecs/WorldComponentSchema.h>
#include <jobs/AsyncTaskQueue.h>
#include <math/MathSchemas.h>
#include <runtime/spawn/GainedMemberSpawns.h>
#include <runtime/spawn/SceneSpawnOverlay.h>
#include <runtime/spawn/SceneSpawnService.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/scene/SceneInstance.h>
#include <world/scene/SceneInstanceIndex.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneStateLists.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <gtest/gtest.h>

#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <vector>

class AuthoredEventDispatcher;

class GainingZone
{
public:
    static constexpr ZoneId kRoom{ 0x71 };

    GainingZone(std::initializer_list<PersistentEntityId> authored, AuthoredEventDispatcher* events = nullptr)
        : Log(Logging.AddSink<CapturedLog>())
        , Context(Logging)
        , Schema(EngineSchema(Serializers))
        , Runtime(Schema)
        , Tasks(0)
        , Registry(Logging)
        , Scenes(Logging)
        , SceneLoader(Logging, &Scenes, &Serializers)
        , Assets(Logging, Registry)
        , Spawns(Runtime, Schema, Serializers, Tasks, Logging)
        , Gained(Runtime, Spawns, Logging, events)
        , Authored(authored)
    {
        RegisterAssetKind(Assets, AssetType::Scene, SceneLoader, &Scenes);
        Spawns.ConnectAssets(&Assets, &Scenes);
        Entities().SetResource(ZoneStateSerialization{
            .Serializers = &Serializers, .Context = &Context, .SourcePackage = [this](AssetId source) {
                return SpawnSourcePackage(Assets, Scenes, Serializers, source);
            } });
        Store().KeepLevelState();
    }

    static JsonValue Placed(Vec3d at)
    {
        Transform3f place = Transform3f::Identity();
        place.Position = at;
        return JsonValue(JsonValue::Object{ { "local", ToJson(place) } });
    }

    std::string Publish(const SmapContents& contents, std::string_view name, AssetId id)
    {
        const std::string test = ::testing::UnitTest::GetInstance()->current_test_info()->name();
        Published.push_back(
            std::make_unique<TempSmapScene>(Registry, Serializers, contents, test + "_" + std::string(name), id));
        return Published.back()->Path;
    }

    World& Entities() { return Runtime.Entities(); }
    ZoneStateStore& Store() { return Entities().GetResource<ZoneStateStore>(); }
    ZoneStateScope Scope() { return Store().Scope({ .Kind = LevelKind::World, .Name = "armoury" }, kRoom); }
    EntityId Resolve(PersistentEntityId id) { return Entities().GetResource<PersistentEntityIndex>().TryResolve(id); }
    PersistentEntityId IdOf(EntityId entity) { return Entities().TryGet<PersistentIdComponent>(entity)->Id; }
    StoragePartitionId Partition() { return Runtime.FindZone(kRoom)->Partition; }

    void Import()
    {
        constexpr ZoneParticipation logic{ .Visible = false, .Physics = false, .Logic = true, .Audio = false };
        ZoneImportError error;
        ASSERT_TRUE(ImportZonePackage(Runtime, Schema, kRoom, Room(), Serializers, Context, logic, &error, Scope()))
            << error.Message;
        FinishResidency();
    }

    void Participate(ZoneParticipation participation)
    {
        ASSERT_TRUE(Runtime.RequestParticipation(kRoom, participation));
        FinishResidency();
    }

    void Detach()
    {
        ASSERT_TRUE(Runtime.RequestDetach(kRoom));
        FinishResidency();
    }

    void Drain()
    {
        Gained.Request();
        (void)Tasks.PumpWork();
        (void)Tasks.DrainCompletions();
        Spawns.Pump();
        Gained.Settle();
    }

    std::vector<GainedZoneMember> Members()
    {
        for (const DurableLevelState& level : Store().ExportDurable())
            for (const DurableZoneState& state : level.Zones)
                if (state.Zone == kRoom && state.Lists != nullptr)
                    for (const ZoneStateList& list :
                         DecodeZoneLists(*state.Lists).value_or(std::vector<ZoneStateList>{}))
                        if (list.Name == kGainedZoneList)
                            return DecodeGainedList(list.Payload).value_or(std::vector<GainedZoneMember>{});
        return {};
    }

    std::vector<EntityId> GroupOf(EntityId root)
    {
        const SceneInstance* instance = Entities().TryGet<SceneInstance>(root);
        if (instance == nullptr)
            return {};
        const std::span<const EntityId> members = Entities().GetResource<SceneInstanceIndex>().Entities(instance->Id);
        return { members.begin(), members.end() };
    }

    EntityId ChildOf(EntityId root)
    {
        for (const EntityId member : GroupOf(root))
            if (const Parent* parent = Entities().TryGet<Parent>(member); parent != nullptr && parent->Entity == root)
                return member;
        return {};
    }

    LoggingProvider Logging;
    CapturedLog& Log;
    SceneSerializationContext Context;
    ComponentSerializerRegistry Serializers;
    WorldComponentSchema Schema;
    RuntimeWorld Runtime;
    AsyncTaskQueue Tasks;
    AssetRegistry Registry;
    SceneCache Scenes;
    SceneAssetLoader SceneLoader;
    AssetSystem Assets;
    SceneSpawnService Spawns;
    GainedMemberSpawns Gained;
    // What runs in the zone residency phase, if anything.
    std::function<void(std::span<const ZoneResidencyChange>)> WhileChanging;

private:
    static WorldComponentSchema EngineSchema(ComponentSerializerRegistry& serializers)
    {
        WorldComponentSchema schema;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    EntityBuildPackage Room() const
    {
        EntityBuildPackage package;
        for (const PersistentEntityId id : Authored)
        {
            const PackageEntityId entity = package.CreateEntity();
            EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { id }));
            EXPECT_TRUE(package.SetPersistentId(entity, id));
            EXPECT_TRUE(package.AddComponent<LocalTransform>(entity, LocalTransform{}));
        }
        return package;
    }

    void FinishResidency()
    {
        Runtime.FlushLifecycleRequests();
        const std::span<const ZoneResidencyChange> changes = Runtime.BeginResidencyProcessing();
        if (WhileChanging)
            WhileChanging(changes);
        Runtime.FinalizeResidencyProcessing();
    }

    std::vector<PersistentEntityId> Authored;
    std::vector<std::unique_ptr<TempSmapScene>> Published;
};
