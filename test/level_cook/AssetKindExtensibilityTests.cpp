// An asset kind the front door was built without, brought by a module: a stager,
// a cache, and one registration on the front door. Everything downstream --
// the load, the component that owns the reference, the scene that persists
// it, the editor field that edits it -- has to work without a central edit.
// That is what makes a module-defined kind cost what a built-in one costs.

#include "document/AssetFieldIo.h"

#include <core/assets/LooseFile.h>
#include <core/assets/AssetRefCodec.h>
#include <assets/runtime/AssetSystem.h>
#include <core/assets/AssetCache.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetLease.h>
#include <core/assets/AssetRef.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetStager.h>
#include <core/assets/AssetStoreTable.h>
#include <core/handle/Handle.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>
#include <core/logging/LoggingProvider.h>
#include <core/metadata/Field.h>
#include <core/metadata/TypeSchema.h>
#include <core/serialization/FourCC.h>
#include <ecs/ComponentTraits.h>
#include <ecs/ComponentTypeId.h>
#include <ecs/World.h>
#include <world/ComponentAssetOwnership.h>
#include <world/ComponentRegistrar.h>
#include <world/registry/Registry.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/serialization/SceneSerializer.h>

#include <gtest/gtest.h>

#include <any>
#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace
{
    using RouteHandle = Handle<struct RouteHandleTag>;

    struct RouteEntry
    {
        std::string Source;
        std::uint32_t Generation = 0;
        std::uint32_t RefCount = 0;
        std::string PathKey;
        bool Alive = false;
    };

    // The whole of a module's cache: the generic pool does residency and
    // reference counting, the module says what an entry holds.
    class RouteCache final
        : public AssetCache<RouteCache, RouteHandle, RouteEntry, AssetType::Navigation>
    {
    public:
        RouteCache() { ReserveNullSlot(); }
        ~RouteCache() override { FreeAllEntries(); }

        RouteHandle Insert(std::string_view path, std::string source)
        {
            RouteEntry entry;
            entry.Source = std::move(source);
            entry.Alive = true;
            return AllocNamedHandle(path, std::move(entry));
        }

        std::uint32_t ReferencesTo(std::string_view path) const
        {
            const RouteEntry* entry = Resolve(FindRegisteredHandle(path));
            return entry ? entry->RefCount : 0;
        }

    private:
        friend class AssetCache<RouteCache, RouteHandle, RouteEntry, AssetType::Navigation>;

        void OnFree(RouteEntry& entry) { entry.Alive = false; }
        bool IsEntryLive(const RouteEntry& entry) const { return entry.Alive; }
    };

    // Decoding is not under test; the record's own path stands in for the
    // bytes a real stager would read from the byte source.
    class RouteStager final : public IAssetStager
    {
    public:
        AssetStaging LoadStaged(const AssetRecord& record, const AssetCatalog&) override
        {
            AssetStaging staged;
            staged.Record = record;
            staged.Payload = std::string(record.Path);
            return staged;
        }
    };

    struct RouteBinding
    {
        RouteHandle Route;
    };

    constexpr std::string_view kPatrol = "asset://routes/patrol.sroute";
    constexpr std::string_view kIdle = "asset://routes/idle.sroute";

    AssetFieldValue Value(std::string_view path)
    {
        AssetFieldValue value;
        value.Refs.push_back(AssetRef{ .Type = AssetType::Navigation, .Path = std::string(path) });
        return value;
    }
}

template <>
struct TypeSchema<RouteBinding>
{
    static constexpr std::string_view Name = "test.route_binding";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('T', 'R', 'T', 'E');

    static auto Fields()
    {
        return std::tuple{
            MakeField("route", &RouteBinding::Route).AsAsset(AssetType::Navigation),
        };
    }
};

SENCHA_DECLARE_COMPONENT_TYPE(RouteBinding, "test.route_binding");

template <>
struct ComponentTraits<RouteBinding> : SchemaAssetOwnership<RouteBinding>
{
};

namespace
{
    class AssetKindExtensibility : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            AssetKindRegistration kind;
            kind.Type = AssetType::Navigation;
            kind.Name = "Route";
            kind.RuntimeExtensions = { ".sroute" };
            kind.Stager = &Stager;
            kind.Store = &Routes;
            kind.Commit = [this](AssetStaging&& staged)
            {
                const RouteHandle handle = Routes.Insert(
                    staged.Record.Path, std::any_cast<std::string>(std::move(staged.Payload)));
                return AssetLease::Adopt(AssetType::Navigation, Routes, handle.ToToken());
            };
            ASSERT_TRUE(Assets.Kinds().Register(std::move(kind)));

            for (std::string_view path : { kPatrol, kIdle })
            {
                AssetRecord record;
                record.Type = AssetType::Navigation;
                record.SourceKind = AssetSourceKind::File;
                record.Path = std::string(path);
                record.Content = LooseFile(std::string(path));
                ASSERT_TRUE(Registry_.Register(record));
            }

            ComponentRegistrar registrar(Scene.Components);
            registrar.Add<RouteBinding>();
            RegisterComponent<RouteBinding>(Serializers);
            Scene.Components.SetResource(Assets.Stores());
        }

        EntityId TheOnlyEntity()
        {
            EntityId found{};
            Scene.Components.ForEachComponent<RouteBinding>(
                [&](EntityId entity, const RouteBinding&) { found = entity; });
            return found;
        }

        LoggingProvider Logging;
        AssetRegistry Registry_{ Logging };
        RouteStager Stager;
        RouteCache Routes;
        AssetSystem Assets{ Logging, Registry_ };
        ComponentSerializerRegistry Serializers;
        Registry Scene;
    };
}

TEST_F(AssetKindExtensibility, TheFrontDoorLoadsAKindItWasBuiltWithout)
{
    EXPECT_TRUE(Assets.HasStore(AssetType::Navigation));
    EXPECT_EQ(Assets.Stores().Find(AssetType::Navigation, AssetArity::Single), &Routes);

    {
        const AssetLease lease = Assets.LoadLease(kPatrol, AssetType::Navigation);
        ASSERT_TRUE(lease.IsValid());
        EXPECT_EQ(Routes.ReferencesTo(kPatrol), 1u);
        EXPECT_EQ(Assets.GetPathForLease(AssetType::Navigation, lease.OpaqueToken()), kPatrol);

        const AssetLease again = Assets.LoadLease(kPatrol, AssetType::Navigation);
        EXPECT_EQ(Routes.ReferencesTo(kPatrol), 2u) << "a resident path is shared, not re-staged";
    }
    EXPECT_FALSE(Routes.IsResident(kPatrol));
}

TEST_F(AssetKindExtensibility, ASceneLoadedComponentOwnsTheReference)
{
    const auto parsed = JsonParse(R"({
        "version": 1,
        "entities": [
            { "components": { "test.route_binding": { "route": "asset://routes/patrol.sroute" } } }
        ]
    })");
    ASSERT_TRUE(parsed.has_value());

    SceneSerializationContext context(Logging, &Assets);
    ASSERT_TRUE(LoadSceneJson(*parsed, Scene, Serializers, context));

    EXPECT_EQ(Routes.ReferencesTo(kPatrol), 1u)
        << "the load's own reference was handed to the component, not kept beside it";

    Scene.Components.DestroyEntity(TheOnlyEntity());
    EXPECT_FALSE(Routes.IsResident(kPatrol));
}

TEST_F(AssetKindExtensibility, ASavedSceneNamesTheRouteBack)
{
    const EntityId entity = Scene.Components.CreateEntity();
    {
        AssetLease loaded = Assets.LoadLease(kPatrol, AssetType::Navigation);
        ASSERT_TRUE(loaded.IsValid());
        Scene.Components.AddComponent(entity, RouteBinding{ RouteHandle::FromToken(loaded.OpaqueToken()) });
    }
    EXPECT_EQ(Routes.ReferencesTo(kPatrol), 1u);

    SceneSerializationContext context(Logging, &Assets);
    const JsonValue saved = SaveSceneJson(Scene, Serializers, context);

    const JsonValue* binding = saved.Find("entities")->AsArray().at(0)
        .Find("components")->Find("test.route_binding");
    ASSERT_NE(binding, nullptr);
    const std::optional<AssetRef> written = AssetRefFromJson(*binding->Find("route"));
    ASSERT_TRUE(written.has_value());
    EXPECT_EQ(written->Path, kPatrol);
}

TEST_F(AssetKindExtensibility, TheEditorEditsTheFieldLikeAnyOther)
{
    RouteHandle field{};

    ApplyAssetField(Assets, AssetType::Navigation, AssetArity::Single, &field, Value(kPatrol));
    EXPECT_EQ(Routes.ReferencesTo(kPatrol), 1u);
    EXPECT_EQ(ReadAssetField(Assets, AssetType::Navigation, AssetArity::Single, &field).Refs.at(0).Path,
              kPatrol);

    ApplyAssetField(Assets, AssetType::Navigation, AssetArity::Single, &field, Value(kIdle));
    EXPECT_FALSE(Routes.IsResident(kPatrol));
    EXPECT_EQ(Routes.ReferencesTo(kIdle), 1u);

    ApplyAssetField(Assets, AssetType::Navigation, AssetArity::Single, &field, AssetFieldValue{});
    EXPECT_FALSE(field.IsValid());
    EXPECT_FALSE(Routes.IsResident(kIdle));
}
