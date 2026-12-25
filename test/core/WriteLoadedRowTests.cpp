#include <core/logging/LoggingProvider.h>
#include <core/metadata/Field.h>
#include <core/serialization/FourCC.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/World.h>
#include <world/serialization/ComponentSerializer.h>

#include <gtest/gtest.h>

#include <map>
#include <string_view>
#include <tuple>

namespace
{
    // Holds a reference to one asset while it is on an entity.
    struct AssetHolder
    {
        int Asset = 0;
    };

    struct AssetReferences
    {
        std::map<int, int> Counts;
    };
}

template <>
struct TypeSchema<AssetHolder>
{
    static constexpr std::string_view Name = "test.asset_holder";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('A', 'S', 'H', 'O');
    static auto Fields() { return std::tuple{ MakeField("asset", &AssetHolder::Asset) }; }
};

template <>
struct ComponentTraits<AssetHolder>
{
    static void OnAdd(AssetHolder& holder, World& world, EntityId)
    {
        ++world.GetResource<AssetReferences>().Counts[holder.Asset];
    }

    static void OnRemove(const AssetHolder& holder, World& world, EntityId)
    {
        std::map<int, int>& counts = world.GetResource<AssetReferences>().Counts;
        if (--counts[holder.Asset] == 0)
            counts.erase(holder.Asset);
    }
};

namespace
{
    struct LoadingWorld
    {
        LoadingWorld()
        {
            Entities.AddResource<AssetReferences>();
            Entities.RegisterComponent<AssetHolder>();
        }

        void Load(EntityId entity, int asset)
        {
            const JsonValue saved(JsonValue::Object{ { "asset", JsonValue(asset) } });
            JsonReadArchive archive(saved);
            ASSERT_TRUE(Holders.LoadIntoWorld(archive, entity, Entities, Context));
            ASSERT_EQ(Entities.TryGet<AssetHolder>(entity)->Asset, asset);
        }

        const std::map<int, int>& References() { return Entities.GetResource<AssetReferences>().Counts; }

        LoggingProvider Logging;
        SceneSerializationContext Context{ Logging };
        ComponentSerializer<AssetHolder> Holders;
        World Entities;
    };

    using Counts = std::map<int, int>;
}

TEST(WriteLoadedRow, AComponentLoadedOverLetsGoOfWhatTheOldOneHeld)
{
    LoadingWorld world;
    const EntityId entity = world.Entities.CreateEntity();
    world.Load(entity, 7);
    EXPECT_EQ(world.References(), (Counts{ { 7, 1 } }));

    world.Load(entity, 8);
    EXPECT_EQ(world.References(), (Counts{ { 8, 1 } }));
    world.Load(entity, 8);
    EXPECT_EQ(world.References(), (Counts{ { 8, 1 } })) << "the same value read again";

    world.Entities.DestroyEntity(entity);
    EXPECT_TRUE(world.References().empty());
}

TEST(WriteLoadedRow, AnUnwrittenRowLetsGoOfNothing)
{
    LoadingWorld world;
    world.Load(world.Entities.CreateEntity(), 0);
    ArchetypeSignature holding;
    holding.set(world.Entities.GetComponentId<AssetHolder>());
    const EntityId unwritten = world.Entities.CreateEntityWithSignature(holding);

    world.Context.Rows = LoadedRow::Unwritten;
    world.Load(unwritten, 7);
    EXPECT_EQ(world.References(), (Counts{ { 0, 1 }, { 7, 1 } }));
}
