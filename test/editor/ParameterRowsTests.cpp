#include "data/DataDocumentSet.h"
#include "data/DataProperties.h"
#include "documents/DocumentSourceSet.h"
#include "presenters/PropertySheet.h"
#include "../support/LooseContent.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonEquals.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>

// The settings of an asset a record names, shown where the record gives them: every one it
// declares by its label and unit, what is changed told from what is not, and a way back.
namespace
{
constexpr std::string_view kNear = "$.data.position_parameters{near}";
constexpr std::string_view kFar = "$.data.position_parameters{far}";
constexpr std::string_view kSchool = "$.data.position_parameters{school}";

struct ParameterRowsTest : testing::Test
{
    std::filesystem::path Root = std::filesystem::temp_directory_path()
        / ("sencha_parameter_rows_" + std::to_string(std::random_device{}()));
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    DocumentSourceSet Sources;
    DataDocumentStore Store{ Assets, Sources };
    std::unique_ptr<DataDocumentSet> Set;
    std::unique_ptr<DataProperties> Properties;
    DataDocument* Document = nullptr;
    mutable std::vector<PropertyNode> Nodes;

    void SetUp() override
    {
        std::filesystem::create_directories(Root / "data");
        Write("ring.sdata", Ring(R"({ "key": "near", "label": "Nearest", "summary": "No closer than this.",
                                      "units": "m", "default": 3, "min": 0, "max": 20 },
                                    { "key": "far", "default": 9 },
                                    { "key": "school", "type": "string", "default_text": "frost" })"));
        Write("plain.sdata", Ring(""));
        Write("approach.sdata", R"({ "type": "decision.tactic", "version": 1, "data": {
            "ability": "asset://data/move.sdata", "position": "asset://data/ring.sdata" } })");
        Write("rush.sdata", R"({ "type": "decision.tactic", "version": 1, "extends": "asset://data/approach.sdata",
            "data": {} })");
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Set = std::make_unique<DataDocumentSet>(
            Store, DataDocumentSetConfig{ .ContentRoot = Root,
                                          .Subtypes = { "decision.tactic", "candidates.evaluation" } });
        Properties = std::make_unique<DataProperties>(*Set, [this] { return Document; });
        Show("approach");
    }

    void TearDown() override
    {
        Sources.DiscardAll();
        Properties.reset();
        Set.reset();
        std::error_code ec;
        std::filesystem::remove_all(Root, ec);
    }

    static std::string Ring(std::string_view parameters)
    {
        return std::string(R"({ "type": "candidates.evaluation", "version": 1, "data": { "parameters": [ )")
             + std::string(parameters)
             + R"( ], "generators": [ { "generator": "candidates.generator.ring", "arguments": { "outer_radius": 5 } } ] } })";
    }

    void Write(const std::string& name, std::string_view text) const
    {
        std::ofstream(Root / "data" / name, std::ios::trunc) << text;
    }

    void Show(std::string_view name)
    {
        std::string error;
        Document = Set->OpenOrFocus("asset://data/" + std::string(name) + ".sdata", error);
        ASSERT_NE(Document, nullptr) << error;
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

    [[nodiscard]] const PropertyNode* Find(std::string_view key) const
    {
        Nodes = Properties->Nodes();
        return Within(Nodes, key);
    }

    [[nodiscard]] PropertyNode Row(std::string_view key) const
    {
        const PropertyNode* row = Find(key);
        EXPECT_NE(row, nullptr) << key;
        return row != nullptr ? *row : PropertyNode{};
    }

    PropertyEditResult Commit(std::string_view key, std::string_view value)
    {
        return Properties->BeginEdit(key) ? Properties->CommitEdit(key, value) : PropertyEditResult::Refused;
    }

    [[nodiscard]] static std::string WayBack(const PropertyNode& row)
    {
        const auto verb = std::ranges::find(row.Descriptor.Verbs, "revert", &PropertyVerb::Id);
        return verb != row.Descriptor.Verbs.end() ? verb->Label : std::string{};
    }

    // What the document itself gives, as its file will have it.
    [[nodiscard]] std::string Given() const
    {
        const JsonValue* list = Document->Data()->Find("position_parameters");
        return list != nullptr ? JsonStringify(*list) : "nothing";
    }

    static std::string Same(std::string_view json) { return JsonStringify(*JsonParse(json)); }
};
} // namespace

TEST_F(ParameterRowsTest, EverySettingTheNamedAssetDeclaresIsARowBeforeAnyIsGiven)
{
    const PropertyNode near = Row(kNear);
    EXPECT_EQ(near.Descriptor.Label, "Nearest (m)");
    EXPECT_EQ(near.Descriptor.Kind, PropertyKind::Number);
    EXPECT_EQ(near.Value, "3");
    EXPECT_EQ(near.Descriptor.Max, 20.0);
    EXPECT_EQ(near.Descriptor.Tooltip, "as asset://data/ring.sdata has it — No closer than this.");
    EXPECT_FALSE(near.Descriptor.Changed);
    EXPECT_EQ(WayBack(near), "");
    EXPECT_EQ(Row(kFar).Descriptor.Label, "far") << "a setting with no label goes by its key";
    EXPECT_EQ(Row(kSchool).Value, "frost");
    EXPECT_EQ(Given(), "nothing") << "showing them gives none";
}

TEST_F(ParameterRowsTest, AChangedSettingLooksChangedAndGoesBackLeavingNothing)
{
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    EXPECT_EQ(Given(), Same(R"([ { "key": "near", "value": 6 } ])"));
    EXPECT_TRUE(Row(kNear).Descriptor.Changed);
    EXPECT_EQ(WayBack(Row(kNear)), "Back to 3");
    EXPECT_FALSE(Row(kFar).Descriptor.Changed) << "only what was changed is marked";

    PropertySheet sheet;
    const std::vector<UiRow> rows = sheet.Present(*Properties);
    EXPECT_TRUE(rows[*sheet.IndexOf(kNear)].Changed);
    EXPECT_FALSE(rows[*sheet.IndexOf(kFar)].Changed);

    ASSERT_EQ(Commit(kSchool, "ember"), PropertyEditResult::Applied);
    EXPECT_EQ(Properties->Act(kNear, "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Given(), Same(R"([ { "key": "school", "text": "ember" } ])"));
    EXPECT_EQ(Properties->Act(kSchool, "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Given(), "nothing") << "the last one put back takes the empty list with it";

    Store.StepDocument(Document->VirtualPath(), DocumentStep::Undo);
    EXPECT_EQ(Row(kSchool).Value, "ember") << "a way back is one step, undone like any other";
}

TEST_F(ParameterRowsTest, ADraggedSettingIsOneStep)
{
    ASSERT_TRUE(Properties->BeginEdit(kNear));
    EXPECT_EQ(Properties->PreviewEdit(kNear, "4"), PropertyEditResult::Applied);
    EXPECT_EQ(Properties->PreviewEdit(kNear, "5"), PropertyEditResult::Applied);
    EXPECT_EQ(Properties->CommitEdit(kNear, "7"), PropertyEditResult::Applied);
    Store.StepDocument(Document->VirtualPath(), DocumentStep::Undo);
    EXPECT_EQ(Given(), "nothing");

    ASSERT_TRUE(Properties->BeginEdit(kNear));
    EXPECT_EQ(Properties->PreviewEdit(kNear, "4"), PropertyEditResult::Applied);
    Properties->CancelEdit(kNear);
    EXPECT_EQ(Given(), "nothing");
}

TEST_F(ParameterRowsTest, AValueStopsAtALimitAndOneOfTheWrongKindIsRefused)
{
    ASSERT_TRUE(Properties->BeginEdit(kNear));
    EXPECT_EQ(Properties->PreviewEdit(kNear, "21"), PropertyEditResult::Applied);
    EXPECT_EQ(Properties->CommitEdit(kNear, "34"), PropertyEditResult::Applied) << "a drag past the limit keeps the drag";
    EXPECT_EQ(Row(kNear).Value, "20");
    EXPECT_EQ(Commit(kNear, "-4"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "0");
    EXPECT_EQ(Commit(kNear, "close"), PropertyEditResult::Refused);
    EXPECT_EQ(Commit("$.data.position_parameters{nobody}", "1"), PropertyEditResult::Gone);
}

TEST_F(ParameterRowsTest, NamingAnotherAssetShowsItsSettingsAndWhatNoLongerFits)
{
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    ASSERT_EQ(Commit("$.data.position", "asset://data/plain.sdata"), PropertyEditResult::Applied);
    EXPECT_EQ(Find(kFar), nullptr);
    EXPECT_TRUE(Row(kNear).Descriptor.ReadOnly);
    EXPECT_EQ(Row(std::string(kNear) + "!").Value, "'near' is not declared");
    EXPECT_EQ(Properties->Act(kNear, "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Given(), "nothing");
    EXPECT_EQ(Find("$.data.position_parameters"), nullptr) << "an asset with no settings shows no empty list";
}

TEST_F(ParameterRowsTest, AnAssetThatCannotBeReadLeavesTheListAsItIsWritten)
{
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    ASSERT_EQ(Commit("$.data.position", "asset://data/missing.sdata"), PropertyEditResult::Applied);
    EXPECT_EQ(Row("$.data.position_parameters[0].key").Value, "near");
}

TEST_F(ParameterRowsTest, AChangeToTheDeclarationShowsAtOnce)
{
    ASSERT_EQ(Row(kFar).Value, "9");
    DataDocument* const tactic = Document;
    Show("ring");
    ASSERT_EQ(Commit("$.data.parameters[1].default", "12"), PropertyEditResult::Applied);
    Document = tactic;
    EXPECT_EQ(Row(kFar).Value, "12") << "from the open document, unsaved";

    Write("plain.sdata", Ring(R"({ "key": "only", "default": 2 })"));
    ASSERT_EQ(Commit("$.data.position", "asset://data/plain.sdata"), PropertyEditResult::Applied);
    ASSERT_EQ(Row("$.data.position_parameters{only}").Value, "2");
    Write("plain.sdata", Ring(R"({ "key": "only", "default": 5 })"));
    (void)Store.FileChangedOnDisk(Root / "data" / "plain.sdata");
    EXPECT_EQ(Row("$.data.position_parameters{only}").Value, "5") << "from the file of one that is not open";
}

TEST_F(ParameterRowsTest, AVariantGoesBackToWhatItInheritsAndNotToTheDeclaration)
{
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    Show("rush");
    EXPECT_EQ(Row(kNear).Value, "6");
    EXPECT_FALSE(Row(kNear).Descriptor.Changed) << "changed by what it extends, not here";
    EXPECT_TRUE(Row(kNear).Descriptor.Tooltip.starts_with("inherited from asset://data/approach.sdata"));

    ASSERT_EQ(Commit(kNear, "8"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "8");
    EXPECT_TRUE(Row(kNear).Descriptor.Changed);
    EXPECT_EQ(WayBack(Row(kNear)), "Back to 6");
    EXPECT_EQ(Properties->Act(kNear, "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "6");
    EXPECT_TRUE(JsonEquals(*Document->Data(), *JsonParse("{}"))) << JsonStringify(*Document->Data());

    ASSERT_EQ(Commit(kFar, "11"), PropertyEditResult::Applied) << "one that what it extends does not give";
    EXPECT_EQ(Row(kFar).Value, "11");
    EXPECT_EQ(WayBack(Row(kFar)), "Back to 9");
    EXPECT_EQ(Properties->Act(kFar, "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kFar).Value, "9");
}

TEST_F(ParameterRowsTest, AVariantThatTakesASettingAwayMaySetItAgain)
{
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    Write("calm.sdata", R"({ "type": "decision.tactic", "version": 1, "extends": "asset://data/approach.sdata",
        "data": { "position_parameters": { "near": null } } })");
    (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    Show("calm");
    EXPECT_EQ(Row(kNear).Value, "3");
    EXPECT_EQ(WayBack(Row(kNear)), "Back to 6");
    ASSERT_EQ(Commit(kNear, "4"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "4");
    EXPECT_EQ(Properties->Act(kNear, "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "6");
}

TEST_F(ParameterRowsTest, ASettingThatCountsSomethingStaysWhole)
{
    Write("plain.sdata", Ring(R"({ "key": "near", "default": 3, "min": 1, "whole": true })"));
    ASSERT_EQ(Commit("$.data.position", "asset://data/plain.sdata"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Descriptor.Step, 1.0);
    ASSERT_EQ(Commit(kNear, "4.4"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "4");
    ASSERT_EQ(Commit(kNear, "0.2"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "1") << "a limit on one side alone holds too";
}

TEST_F(ParameterRowsTest, ASettingWhoseKindChangedIsSetAfresh)
{
    ASSERT_EQ(Commit(kSchool, "ember"), PropertyEditResult::Applied);
    Write("plain.sdata", Ring(R"({ "key": "school", "default": 2 })"));
    ASSERT_EQ(Commit("$.data.position", "asset://data/plain.sdata"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(std::string(kSchool) + "!").Value, "'school' is a number, not text");
    ASSERT_EQ(Commit(kSchool, "4"), PropertyEditResult::Applied);
    EXPECT_EQ(Given(), Same(R"([ { "key": "school", "value": 4 } ])"));
    EXPECT_EQ(Find(std::string(kSchool) + "!"), nullptr);
}

TEST_F(ParameterRowsTest, AVariantSetsASettingWhoseInheritedValueIsOfAnotherKind)
{
    ASSERT_EQ(Commit(kSchool, "ember"), PropertyEditResult::Applied);
    Show("rush");
    Write("plain.sdata", Ring(R"({ "key": "school", "default": 2 })"));
    ASSERT_EQ(Commit("$.data.position", "asset://data/plain.sdata"), PropertyEditResult::Applied);
    ASSERT_EQ(Commit(kSchool, "4"), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kSchool).Value, "4");
    EXPECT_EQ(Find(std::string(kSchool) + "!"), nullptr);
}

TEST_F(ParameterRowsTest, AVariantStillInheritsWhatItsBaseComesToGive)
{
    DataDocument* const base = Document;
    Show("rush");
    DataDocument* const variant = Document;
    ASSERT_EQ(Commit(kFar, "11"), PropertyEditResult::Applied) << "while the base gives no setting at all";
    Document = base;
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    ASSERT_EQ(Commit(kFar, "7"), PropertyEditResult::Applied);
    Document = variant;
    EXPECT_EQ(Row(kNear).Value, "6");
    EXPECT_EQ(Row(kFar).Value, "11");
    EXPECT_EQ(WayBack(Row(kFar)), "Back to 7");
    EXPECT_EQ(Properties->Act(kFar, "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kFar).Value, "7");
}

TEST_F(ParameterRowsTest, AVariantThatTakesTheWholeListAwayMayRestoreIt)
{
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    Write("calm.sdata", R"({ "type": "decision.tactic", "version": 1, "extends": "asset://data/approach.sdata",
        "data": { "position_parameters": null } })");
    (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    Show("calm");
    EXPECT_EQ(Properties->Act("$.data.position_parameters", "restore", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Row(kNear).Value, "6");
}

TEST_F(ParameterRowsTest, ASettingPassedOnIsWiredAndNotChanged)
{
    Write("wired.sdata", R"({ "type": "decision.tactic", "version": 1, "data": {
        "parameters": [ { "key": "ring", "default": 5 } ],
        "ability": "asset://data/move.sdata", "position": "asset://data/ring.sdata",
        "position_parameters": [ { "key": "near", "value": { "param": "ring" } } ] } })");
    (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    Show("wired");
    EXPECT_EQ(Row(kNear).Value, "parameter 'ring'");
    EXPECT_FALSE(Row(kNear).Descriptor.Changed);
    EXPECT_EQ(WayBack(Row(kNear)), "Always use 3");
}

TEST_F(ParameterRowsTest, ADeclarationThatCannotBeReadSaysWhyTheListIsShownInstead)
{
    Write("plain.sdata", Ring(R"({ "key": "near", "default": 30, "max": 20 })"));
    ASSERT_EQ(Commit(kNear, "6"), PropertyEditResult::Applied);
    ASSERT_EQ(Commit("$.data.position", "asset://data/plain.sdata"), PropertyEditResult::Applied);
    EXPECT_EQ(Row("$.data.position_parameters[0].key").Value, "near");
    EXPECT_NE(Row("$.data.position_parameters.settings!").Value.find("above its most of 20"), std::string::npos);
}

TEST_F(ParameterRowsTest, AnAssetThatMovedIsFoundWhereItIsNow)
{
    Write("circle.sdata", R"({ "id": "00000000000000a1", "type": "candidates.evaluation", "version": 1, "data": {
        "parameters": [ { "key": "near", "default": 4 } ],
        "generators": [ { "generator": "candidates.generator.ring", "arguments": { "outer_radius": 5 } } ] } })");
    Write("stale.sdata", R"({ "type": "decision.tactic", "version": 1, "data": { "ability": "asset://data/move.sdata",
        "position": { "id": "00000000000000a1", "path": "asset://data/before.sdata" } } })");
    (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    Show("stale");
    EXPECT_EQ(Row(kNear).Value, "4");
}
