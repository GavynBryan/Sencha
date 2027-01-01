#include "data/DataDocumentSet.h"
#include "data/DataProperties.h"
#include "documents/DocumentSourceSet.h"
#include "../support/LooseContent.h"

#include <assets/runtime/RuntimeAssets.h>
#include <attributes/AttributeQueries.h>
#include <audio/SoundDefinition.h>
#include <authored/AuthoredApi.h>
#include <core/assets/AssetRegistry.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <random>

// What a rule's question can be given is laid out by the query it names, and edited as any other member.
namespace
{
constexpr std::string_view kHum = "asset://hum.sdata";
constexpr std::string_view kArguments = "$.data.pitch_follows.arguments";

class ArgumentFieldsTest : public testing::Test
{
protected:
    void SetUp() override
    {
        AuthoredQueryRegistrationScope scope(Queries, "engine");
        DeclareAuthoredApi<AttributeQueries>(nullptr, &scope);
        AuthoredQueryDefinition count;
        count.Name = "test.count";
        count.Arguments.Children = { MakeDataField(DataFieldKind::Entity, "of", "Of"),
                                     MakeDataField(DataFieldKind::GameplayTag, "tag", "Kind"),
                                     MakeOptionalDataField(DataFieldKind::Float, "within", "Within") };
        count.Result = MakeDataField(DataFieldKind::Int, "result", "Result");
        AuthoredQueryDefinition between = count;
        between.Name = "test.between";
        between.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "and", "And"));
        ASSERT_TRUE(scope.Declare(std::move(count)));
        ASSERT_TRUE(scope.Declare(std::move(between)));
        ASSERT_TRUE(scope.Commit());

        std::filesystem::create_directories(Root);
        std::ofstream(Root / "hum.sdata")
            << R"({ "type": "sound.definition", "version": 1, "data": { "variations": [ { "clip": "asset://a.wav" } ],
                "pitch_follows": { "query": "attribute.fraction", "arguments": { "attribute": "Heat", "shape": "round" },
                                   "semitones": 7 } } })";
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Store.SetQueries([this] { return &Queries; });
        Set = std::make_unique<DataDocumentSet>(
            Store, DataDocumentSetConfig{ .ContentRoot = Root, .Subtypes = { std::string(kSoundDefinitionType) } });
        std::string error;
        ASSERT_NE(Document = Set->OpenOrFocus(kHum, error), nullptr) << error;
        Properties = std::make_unique<DataProperties>(*Set, [this] { return Set->Active(); });
    }

    void TearDown() override
    {
        Sources.DiscardAll();
        Properties.reset();
        Set.reset();
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }

    static const PropertyNode* Within(const std::vector<PropertyNode>& nodes, std::string_view key)
    {
        for (const PropertyNode& node : nodes)
        {
            if (node.Key == key)
                return &node;
            if (const PropertyNode* child = Within(node.Children, key))
                return child;
        }
        return nullptr;
    }

    const PropertyNode* Row(std::string_view argument)
    {
        Nodes = Properties->Nodes();
        return Within(Nodes, std::format("{}.{}", kArguments, argument));
    }

    PropertyEditResult Commit(std::string_view key, std::string_view value)
    {
        return Properties->BeginEdit(key) ? Properties->CommitEdit(key, value) : PropertyEditResult::Gone;
    }

    const JsonValue& Arguments() const { return *Document->Data()->Find("pitch_follows")->Find("arguments"); }

    std::filesystem::path Root = std::filesystem::temp_directory_path()
        / ("sencha_argument_fields_" + std::to_string(std::random_device{}()));
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    DocumentSourceSet Sources;
    AuthoredQueryRegistry Queries;
    DataDocumentStore Store{ Assets, Sources };
    std::unique_ptr<DataDocumentSet> Set;
    std::unique_ptr<DataProperties> Properties;
    DataDocument* Document = nullptr;
    std::vector<PropertyNode> Nodes;
};
} // namespace

TEST_F(ArgumentFieldsTest, AnArgumentIsARowOfItsOwnAndTheAskerIsNotOne)
{
    const PropertyNode* attribute = Row("attribute");
    ASSERT_NE(attribute, nullptr);
    EXPECT_EQ(attribute->Descriptor.Label, "Attribute");
    EXPECT_EQ(attribute->Value, "Heat");
    EXPECT_EQ(Row("target"), nullptr) << "whatever the sound comes from";
    EXPECT_EQ(Commit(std::format("{}.attribute", kArguments), "Strain"), PropertyEditResult::Applied);
    EXPECT_EQ(Arguments().Find("attribute")->AsString(), "Strain");
    Document->Undo();
    EXPECT_EQ(Arguments().Find("attribute")->AsString(), "Heat");
}

TEST_F(ArgumentFieldsTest, OneTheQueryDoesNotTakeIsShownToBeTakenAway)
{
    const PropertyNode* shape = Row("shape");
    ASSERT_NE(shape, nullptr);
    EXPECT_EQ(shape->Value, "round");
    EXPECT_EQ(Properties->Act(shape->Key, "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Arguments().Find("shape"), nullptr);
    EXPECT_NE(Arguments().Find("attribute"), nullptr);
}

TEST_F(ArgumentFieldsTest, AnotherQueryHasItsOwnArguments)
{
    ASSERT_EQ(Commit("$.data.pitch_follows.query", "test.count"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit(std::format("{}.tag.tag", kArguments), "enemy"), PropertyEditResult::Applied);
    EXPECT_EQ(Arguments().Find("tag")->Find("tag")->AsString(), "enemy") << "as a query's constants spell a tag";
    EXPECT_EQ(Row("within"), nullptr);
    EXPECT_EQ(Properties->Act(kArguments, "add", "Within"), PropertyEditResult::Applied);
    EXPECT_EQ(Commit(std::format("{}.within", kArguments), "2.5"), PropertyEditResult::Applied);
    EXPECT_DOUBLE_EQ(Arguments().Find("within")->AsNumber(), 2.5);
}

TEST_F(ArgumentFieldsTest, OnlyAQueryThatNeedsNobodyElseIsOffered)
{
    Nodes = Properties->Nodes();
    const PropertyNode* query = Within(Nodes, "$.data.pitch_follows.query");
    ASSERT_NE(query, nullptr);
    EXPECT_EQ(query->Descriptor.Choices, (std::vector<std::string>{ "attribute.fraction", "attribute.value", "test.count" }));
}
