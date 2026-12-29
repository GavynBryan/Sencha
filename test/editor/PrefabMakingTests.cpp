#include "../support/LooseContent.h"

#include "authoring/PrefabMaking.h"
#include "data/DataDocumentStore.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/EditorSceneComponentRules.h"
#include "documents/DocumentSourceSet.h"
#include "project/ProjectFileSteps.h"
#include "scene_source/SceneSourceCache.h"

#include <assets/runtime/RuntimeAssets.h>
#include <authored/AuthoredDataRead.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <logic/decision/DecisionProfile.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>

// A prefab made from another on disk: its files, what they come to, and that they go again together.
namespace
{
const std::string kGuard = "asset://prefabs/guard.sscene";
const std::string kMind = "asset://data/guard.sdata";
const std::string kFeet = "asset://data/feet.sdata";
const std::string kArcher = "asset://prefabs/archer.sscene";
const std::string kArcherMind = "asset://data/archer.sdata";

class ProjectFolder
{
protected:
    ProjectFolder()
    {
        std::filesystem::create_directories(Root / "prefabs");
        std::filesystem::create_directories(Root / "data");
    }
    ~ProjectFolder()
    {
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }
    void Write(const std::string& name, std::string_view text) const
    {
        std::ofstream(Root / name, std::ios::trunc) << text;
    }

    std::filesystem::path Root =
        std::filesystem::temp_directory_path() / ("sencha_prefab_making_" + std::to_string(std::random_device{}()));
};

class PrefabMakingTest : protected ProjectFolder, public ::testing::Test
{
protected:
    void SetUp() override
    {
        RegisterDocumentSerializers();
        DataSchema minds;
        minds.TypeName = "test.mind";
        AuthoredValueTraits<DecisionProfile>::Describe(minds.Root);
        DataSchema feet;
        feet.TypeName = "test.feet";
        feet.Root = MakeDataField(DataFieldKind::Record, {}, {});
        for (DataSchema* schema : { &minds, &feet })
        {
            const std::string name = schema->TypeName;
            ASSERT_TRUE(Assets.DataSchemas.Register(std::move(*schema)));
            ASSERT_TRUE(Assets.DataTypes.Register(
                { .Name = name,
                  .Compile = [](const JsonValue&) { return DataAssetCompileResult{ std::make_shared<int>(0), {}, {} }; } }));
        }
        WriteMind("first");
        Write("data/feet.sdata", R"({ "type": "test.feet", "version": 1, "data": {} })");
        Write("prefabs/guard.sscene", R"({ format_version: 3, entities: [ { id: "00000000000000c1", components: {
            Brain: { profile: "asset://data/guard.sdata" }, Feet: { profile: "asset://data/feet.sdata" } } } ] })");
        Scan();
    }

    void WriteMind(const std::string& name)
    {
        Write("data/guard.sdata", R"({ "type": "test.mind", "version": 1, "data": { "name": ")" + name + R"(" } })");
    }
    void Scan() { (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds()); }

    // The guard's archer, its own mind with it.
    std::string Make(PrefabDerivation how)
    {
        const PrefabOrder order{ how, { kGuard, AssetIdOfPath(kGuard), kArcher },
                                 { { kMind, AssetIdOfPath(kMind), kArcherMind } } };
        std::string refused = MakePrefab(order, Scenes, Rules, Data, Files);
        Scan();
        return refused;
    }
    std::string NameOf(const std::string& mind)
    {
        const std::optional<JsonValue> data = Data.ComposedData(mind);
        const JsonValue* name = data.has_value() ? data->Find("name") : nullptr;
        return name != nullptr ? name->AsString() : std::string();
    }

    LoggingProvider Logging;
    RuntimeAssets Assets{ Logging, EditorSceneSerializers() };
    DocumentSourceSet Journal;
    DataDocumentStore Data{ Assets, Journal };
    ProjectFileSteps Files{ { Root }, Journal, {} };
    SceneSourceCache Scenes{ { Root } };
    World Components;
    EditorSceneComponentRules Rules{ Components };
    std::string Error;
};
} // namespace

TEST_F(PrefabMakingTest, OnlyTheDefinitionThatDecidesForItComesAlongUnasked)
{
    const auto definitions = DefinitionsOfPrefab(kGuard, Scenes, Rules, Data, Error);
    ASSERT_TRUE(definitions.has_value()) << Error;
    ASSERT_EQ(definitions->size(), 2u);
    EXPECT_EQ((*definitions)[0].AssetPath, kMind);
    EXPECT_TRUE((*definitions)[0].ComesAlong);
    EXPECT_EQ((*definitions)[1].AssetPath, kFeet);
    EXPECT_FALSE((*definitions)[1].ComesAlong);
}

TEST_F(PrefabMakingTest, AnAbstractDefinitionAlwaysComesAlong)
{
    Write("data/feet.sdata", R"({ "type": "test.feet", "version": 1, "abstract": true, "data": {} })");
    Scan();
    const auto definitions = DefinitionsOfPrefab(kGuard, Scenes, Rules, Data, Error);
    ASSERT_TRUE(definitions.has_value()) << Error;
    ASSERT_EQ(definitions->size(), 2u);
    EXPECT_FALSE((*definitions)[0].OnlyBuiltOn);
    EXPECT_TRUE((*definitions)[1].OnlyBuiltOn);
    EXPECT_TRUE((*definitions)[1].ComesAlong);
}

TEST_F(PrefabMakingTest, AVariantsOwnDefinitionFollowsTheOriginalsAndACopysDoesNot)
{
    for (const PrefabDerivation how : { PrefabDerivation::Variant, PrefabDerivation::Copy })
    {
        WriteMind("first");
        Scan();
        ASSERT_EQ(Make(how), "");
        EXPECT_EQ(NameOf(kArcherMind), "first");
        const auto named = DefinitionsOfPrefab(kArcher, Scenes, Rules, Data, Error);
        ASSERT_TRUE(named.has_value()) << Error;
        ASSERT_EQ(named->size(), 2u);
        EXPECT_EQ((*named)[0].AssetPath, kArcherMind);
        EXPECT_EQ((*named)[1].AssetPath, kFeet) << "what does not come along is shared";

        WriteMind("later");
        Scan();
        EXPECT_EQ(NameOf(kArcherMind), how == PrefabDerivation::Variant ? "later" : "first");

        Journal.Undo();
        EXPECT_FALSE(std::filesystem::exists(Root / "prefabs/archer.sscene"));
        EXPECT_FALSE(std::filesystem::exists(Root / "data/archer.sdata"));
        Scenes.Invalidate(kArcher);
    }
}

TEST_F(PrefabMakingTest, NothingIsMadeWhenOneFileIsThereAlready)
{
    Write("data/archer.sdata", R"({ "type": "test.mind", "version": 1, "data": { "name": "someone's" } })");
    EXPECT_NE(Make(PrefabDerivation::Variant), "");
    EXPECT_FALSE(std::filesystem::exists(Root / "prefabs/archer.sscene"));
    EXPECT_EQ(NameOf(kArcherMind), "someone's");
}

TEST_F(PrefabMakingTest, ACopyWaitsForItsDefinitionToBeSaved)
{
    DataDocument* mind = Data.Open(kMind, Error);
    ASSERT_NE(mind, nullptr) << Error;
    Data.Hold(*mind);
    JsonValue root = mind->CopyRoot();
    root.AsObject().emplace_back("abstract", JsonValue(true));
    mind->BeginEdit();
    mind->PreviewRoot(std::move(root));
    Data.CommitEdit(*mind);
    ASSERT_TRUE(mind->IsDirty());
    EXPECT_NE(Make(PrefabDerivation::Copy).find("unsaved"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(Root / "prefabs/archer.sscene"));

    ASSERT_EQ(Data.SaveDocument(kMind).Status, DocumentSaveStatus::Saved);
    ASSERT_EQ(Make(PrefabDerivation::Copy), "");
    EXPECT_FALSE(Data.IsAbstract(kArcherMind)) << "a copy is there to be used";
}

TEST_F(PrefabMakingTest, APrefabIsCalledByItsPlaceInTheProject)
{
    EditorDocument guard(Logging);
    guard.SetContentRoots({ Root });
    ASSERT_TRUE(guard.SaveAs((Root / "prefabs/captain.sscene").generic_string()));
    EXPECT_EQ(guard.PlaceInProject(), "prefabs/captain.sscene");

    guard.SetContentRoots({ Root / "data" });
    EXPECT_EQ(guard.PlaceInProject(), (Root / "prefabs/captain.sscene").generic_string());
}
