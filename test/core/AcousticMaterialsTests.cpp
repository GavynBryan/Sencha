// What content may say a surface does to sound, and which row a surface answers to.

#include <assets/data/DataType.h>
#include <core/json/JsonParser.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <spatial/acoustic/AcousticMaterials.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace
{
std::string Refusal(std::string_view json)
{
    AcousticMaterialsDeclaration declaration;
    std::string error;
    return ReadDataType(*JsonParse(json), declaration, error) ? std::string() : error;
}

class AcousticMaterialsTest : public ::testing::Test
{
protected:
    GameplayTagId Tag(std::string_view name) { return *Tags.RegisterTag(name); }

    void Declare(std::string_view path, std::vector<AcousticMaterialRow> rows)
    {
        Materials.Declare(path, { .Surfaces = std::move(rows) }, Tags, Errors);
    }

    GameplayTagRegistry Tags;
    AcousticMaterials Materials;
    std::vector<std::string> Errors;
};
} // namespace

TEST(AcousticMaterialsData, OneThatMakesNoSenseIsRefused)
{
    EXPECT_EQ(Refusal(R"({ "surfaces": [ { "surface": "Surface.Carpet", "absorbs": 0.5 }, { "stops": 20 } ] })"), "");
    for (const char* json : {
             R"({ "surfaces": [] })",
             R"({ "surfaces": [ { "surface": "Surface.Carpet", "absorbs": 1.5 } ] })",
             R"({ "surfaces": [ { "surface": "Surface.Carpet", "stops": -1 } ] })",
             R"({ "surfaces": [ { "surface": "Surface.Carpet" }, { "surface": "Surface.Carpet" } ] })",
             R"({ "surfaces": [ { "stops": 20 }, { "surface": "Surface.Carpet" } ] })",
             R"({ "surfaces": [ { "surface": "Surface.Metal" }, { "surface": "Surface.Metal.Grate" } ] })",
         })
        EXPECT_NE(Refusal(json), "") << json;
    EXPECT_EQ(Refusal(R"({ "surfaces": [ { "surface": "Surface.Metal" }, { "surface": "Surface.Metalwork" } ] })"), "");
}

TEST_F(AcousticMaterialsTest, TheFirstRowThatAnswersCounts)
{
    const GameplayTagId metal = Tag("Surface.Metal");
    const GameplayTagId grate = Tag("Surface.Metal.Grate");
    const GameplayTagId rusty = Tag("Surface.Metal.Grate.Rusty");
    const GameplayTagId stone = Tag("Surface.Stone");
    EXPECT_FLOAT_EQ(Materials.Of(metal).DecibelsPerSolid, AcousticMaterial{}.DecibelsPerSolid);

    Declare("a", { { .Surface = "Surface.Metal.Grate", .DecibelsPerSolid = 1.0f },
                   { .Surface = "Surface.Metal", .DecibelsPerSolid = 30.0f },
                   { .DecibelsPerSolid = 5.0f } });
    EXPECT_TRUE(Errors.empty());
    EXPECT_FLOAT_EQ(Materials.Of(metal).DecibelsPerSolid, 30.0f);
    EXPECT_FLOAT_EQ(Materials.Of(grate).DecibelsPerSolid, 1.0f);
    EXPECT_FLOAT_EQ(Materials.Of(rusty).DecibelsPerSolid, 1.0f);
    EXPECT_FLOAT_EQ(Materials.Of(stone).DecibelsPerSolid, 5.0f);
    EXPECT_FLOAT_EQ(Materials.Of({}).DecibelsPerSolid, 5.0f);
}

TEST_F(AcousticMaterialsTest, AReloadReplacesWhatItsAssetSaidAndNoOther)
{
    const GameplayTagId carpet = Tag("Surface.Carpet");
    const GameplayTagId tile = Tag("Surface.Tile");
    Declare("a", { { .Surface = "Surface.Carpet", .Absorbs = 0.4f } });
    Declare("b", { { .Surface = "Surface.Carpet", .Absorbs = 0.9f }, { .Surface = "Surface.Tile", .Absorbs = 0.03f } });
    EXPECT_FLOAT_EQ(Materials.Of(carpet).Absorbs, 0.4f) << "the first by path";
    const std::uint64_t before = Materials.Version();
    Declare("a", { { .Surface = "Surface.Carpet", .Absorbs = 0.6f } });
    EXPECT_NE(Materials.Version(), before);
    EXPECT_FLOAT_EQ(Materials.Of(carpet).Absorbs, 0.6f);
    EXPECT_FLOAT_EQ(Materials.Of(tile).Absorbs, 0.03f);
}

TEST_F(AcousticMaterialsTest, ATagNobodyDeclaredIsReportedAndTheRestStands)
{
    const GameplayTagId tile = Tag("Surface.Tile");
    Declare("a", { { .Surface = "Surface.Tyle", .Absorbs = 0.9f }, { .Surface = "Surface.Tile", .Absorbs = 0.03f } });
    ASSERT_EQ(Errors.size(), 1u);
    EXPECT_NE(Errors[0].find("Surface.Tyle"), std::string::npos);
    EXPECT_FLOAT_EQ(Materials.Of(tile).Absorbs, 0.03f);
}

TEST_F(AcousticMaterialsTest, HighsAreSoakedUpNoLessThanTheRest)
{
    const GameplayTagId carpet = Tag("Surface.Carpet");
    Declare("a", { { .Surface = "Surface.Carpet", .Absorbs = 0.5f } });
    EXPECT_FLOAT_EQ(Materials.Of(carpet).AbsorbsHighs, 0.5f);
}
