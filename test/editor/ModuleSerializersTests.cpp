#include "project/ModuleSerializers.h"
#include "vocabulary/GameVocabulary.h"

#include "../runtime/SmapSceneFixture.h"

#include <app/Game.h>
#include <assets/runtime/AssetSystem.h>
#include <assets/runtime/RegisterAssetKind.h>
#include <assets/scene/SceneAssetLoader.h>
#include <assets/scene/SceneCache.h>
#include <core/assets/AssetLease.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/FourCC.h>
#include <ecs/World.h>
#include <world/ComponentRegistrar.h>

#include <gtest/gtest.h>

struct ModuleOnlyComponent
{
    int Value = 0;
};

template <>
struct TypeSchema<ModuleOnlyComponent>
{
    static constexpr std::string_view Name = "test.module_only";
    static constexpr std::uint32_t SceneChunkId = MakeFourCC('T', 'M', 'O', 'D');

    static auto Fields() { return std::tuple{ MakeField("value", &ModuleOnlyComponent::Value) }; }
};

namespace
{
class ModuleWithAComponent final : public Game
{
public:
    void OnRegisterComponents(ComponentRegistrar& components) override { components.Add<ModuleOnlyComponent>(); }
};
}

TEST(ModuleSerializers, AModulesPrefabLoadsForAsLongAsItsSerializersAreLent)
{
    LoggingProvider logging;
    AssetRegistry registry{ logging };
    ComponentSerializerRegistry serializers;
    SceneCache scenes{ logging };
    SceneAssetLoader loader{ logging, &scenes, &serializers };
    AssetSystem assets{ logging, registry };
    RegisterAssetKind(assets, AssetType::Scene, loader, &scenes);

    ModuleWithAComponent module;
    LentComponentSerializers lent = LendModuleSerializers(module, serializers);
    SmapContents contents;
    contents.Entities.emplace_back().Components.emplace_back(
        MakeComponentTypeId("test.module_only"), JsonValue(JsonValue::Object{ { "value", JsonValue(7.0) } }));
    const TempSmapScene prefab(registry, serializers, contents, "module_prefab");
    EXPECT_TRUE(assets.LoadLease(prefab.Path, AssetType::Scene).IsValid());

    lent.TakeBack();
    EXPECT_FALSE(assets.LoadLease(prefab.Path, AssetType::Scene).IsValid());
}

TEST(GameVocabulary, GivesAWorldTheModulesComponentsToo)
{
    ModuleWithAComponent module;
    World world;
    GameVocabularyOf(&module)(world);
    EXPECT_TRUE(world.IsRegistered<ModuleOnlyComponent>());
    EXPECT_FALSE(GameVocabularyOf(nullptr));
}
