// An anatomy that loads says what a body is made of; one that does not names the part at fault
// (docs/gameplay/anatomy.md).

#include <anatomy/AnatomyData.h>
#include <anim/AnimRigData.h>
#include <assets/data/DataDefinitionStaging.h>
#include <core/json/JsonParser.h>
#include <math/Angle.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>
#include <string>
#include <string_view>

namespace
{
constexpr std::string_view kBase = "asset://figure/figure.anatomy.sdata";

std::string Document(std::string_view data, std::string_view head = "")
{
    return std::format(R"({{ "type": "anatomy", "version": 1, {} "data": {} }})", head, data);
}

std::string WithParts(std::string_view parts)
{
    return Document(std::format(R"({{ "skeleton": "asset://figure/figure.sskel", "parts": [ {} ] }})", parts));
}

struct Definitions
{
    DataAssetTypeRegistry Types;
    DataSchemaRegistry Schemas;
    JsonValue Base;

    Definitions()
    {
        RegisterAnatomyData(Types, Schemas);
        RegisterAnimRigData(Types, Schemas);
    }

    DataDefinitionStaging Stage(std::string_view text)
    {
        const std::optional<JsonValue> root = JsonParse(text);
        EXPECT_TRUE(root) << text;
        const AssetCatalog noAssets;
        return StageDataDefinition(*root, { .Types = Types,
                                            .Schemas = &Schemas,
                                            .Catalog = noAssets,
                                            .Read = [this](std::string_view path) -> DataSourceRead {
                                                return { path == kBase ? &Base : nullptr, "does not exist" };
                                            },
                                            .Asset = "asset://figure/other.anatomy.sdata" });
    }

    std::shared_ptr<const AnatomyData> Load(std::string_view text)
    {
        const DataDefinitionStaging staged = Stage(text);
        for (const DataValidationError& error : staged.Errors)
            ADD_FAILURE() << error.Path << " " << error.Message;
        return std::static_pointer_cast<const AnatomyData>(staged.Value);
    }

    std::string FaultIn(std::string_view parts)
    {
        const DataDefinitionStaging staged = Stage(WithParts(parts));
        return staged.Ok() ? std::string("none") : staged.Errors.front().Path + " " + staged.Errors.front().Message;
    }
};

constexpr std::string_view kTorsoAndArm = R"(
    { "name": "torso", "bone": "Spine", "region": "test.region.front",
      "shapes": [ { "type": "box", "half_extents": [0.2, 0.3, 0.1], "center": [0, 0, -0.1] },
                  { "type": "box", "half_extents": [0.2, 0.3, 0.1], "region": "test.region.back" } ] },
    { "name": "arm", "bone": "Arm", "hangs_from": "torso",
      "shapes": [ { "type": "capsule", "radius": 0.05, "half_height": 0.2, "rotation": [0, 0, 90] } ],
      "joint": { "type": "cone", "axis": [0, 2, 0], "swing": 60, "min": -30, "max": 45 } } )";

std::string Chain(int parts, int shapesOfEach)
{
    std::string written;
    for (int part = 0; part < parts; ++part)
    {
        written += std::format(R"({}{{ "name": "p{}", "bone": "b{}", {} "shapes": [)", part == 0 ? "" : ",", part, part,
                               part == 0 ? "" : std::format(R"("hangs_from": "p{}",)", part - 1));
        for (int shape = 0; shape < shapesOfEach; ++shape)
            written += std::format(R"({}{{ "type": "sphere", "radius": 0.1 }})", shape == 0 ? "" : ",");
        written += "] }";
    }
    return written;
}
} // namespace

TEST(AnatomyData, SaysWhatEachPartIsAndHowItHangs)
{
    Definitions definitions;
    const auto anatomy = definitions.Load(WithParts(kTorsoAndArm));
    ASSERT_TRUE(anatomy);
    EXPECT_EQ(anatomy->SkeletonPath, "asset://figure/figure.sskel");
    ASSERT_EQ(anatomy->Parts.size(), 2u);
    const AnatomyPart& torso = anatomy->Parts[0];
    EXPECT_EQ(torso.HangsFrom, kHangsFromNothing);
    ASSERT_EQ(torso.Shapes.size(), 2u);
    EXPECT_EQ(torso.Shapes[0].Region, "test.region.front") << "the part's, where the shape names none";
    EXPECT_EQ(torso.Shapes[1].Region, "test.region.back");
    EXPECT_EQ(torso.Shapes[0].Shape.Center, Vec3d(0.0f, 0.0f, -0.1f));

    const AnatomyPart& arm = anatomy->Parts[1];
    EXPECT_EQ(arm.HangsFrom, 0);
    EXPECT_EQ(arm.Joint.Kind, AnatomyJointKind::Cone);
    EXPECT_EQ(arm.Joint.Axis, Vec3d(0.0f, 1.0f, 0.0f));
    EXPECT_FLOAT_EQ(arm.Joint.Swing, ToRadians(60.0f));
    EXPECT_FLOAT_EQ(arm.Joint.MinTurn, ToRadians(-30.0f));
    EXPECT_FLOAT_EQ(arm.Joint.MaxTurn, ToRadians(45.0f));
    const Vec3d along = arm.Shapes[0].Shape.Orientation.RotateVector(Vec3d::Up());
    EXPECT_NEAR(std::abs(along.X), 1.0f, 1e-5f);
}

TEST(AnatomyData, AVariantChangesOnePartAndKeepsTheRest)
{
    Definitions definitions;
    definitions.Base = *JsonParse(WithParts(kTorsoAndArm));
    const auto heavy = definitions.Load(Document(
        R"({ "mass": 120, "parts": { "arm": { "region": "test.region.arm", "joint": { "swing": 20 } } } })",
        std::format(R"("extends": "{}",)", kBase)));
    ASSERT_TRUE(heavy);
    EXPECT_FLOAT_EQ(heavy->Mass, 120.0f);
    ASSERT_EQ(heavy->Parts.size(), 2u);
    EXPECT_EQ(heavy->Parts[1].Shapes[0].Region, "test.region.arm");
    EXPECT_FLOAT_EQ(heavy->Parts[1].Joint.Swing, ToRadians(20.0f));
    EXPECT_FLOAT_EQ(heavy->Parts[1].Joint.MaxTurn, ToRadians(45.0f)) << "what it does not restate is kept";
}

TEST(AnatomyData, AFaultNamesThePart)
{
    constexpr std::string_view ball = R"("shapes": [ { "type": "sphere", "radius": 0.1 } ])";
    const auto part = [&](std::string_view name, std::string_view rest) {
        return std::format(R"({{ "name": "{}", "bone": "b", {} {} }})", name, rest, ball);
    };
    const std::string root = part("root", "");
    struct Case
    {
        std::string Parts;
        const char* At;
        const char* Says;
    };
    const Case cases[] = {
        { root + "," + part("arm", R"("hangs_from": "chest",)"), "$.data.parts[1].hangs_from", "'arm' hangs from 'chest'" },
        { root + "," + part("a", R"("hangs_from": "b",)") + "," + part("b", R"("hangs_from": "a",)"),
          "$.data.parts[1].hangs_from", "'a' hangs from itself" },
        { root + "," + part("a", R"("hangs_from": "a",)"), "$.data.parts[1].hangs_from", "'a' hangs from itself" },
        { root + "," + part("other", ""), "$.data.parts[1].hangs_from", "'root' and 'other'" },
        { root + "," + root, "$.data.parts", "root" },
        { R"({ "name": "flat", "bone": "b", "shapes": [ { "type": "sphere" } ] })", "$.data.parts[0].shapes[0]",
          "'flat' has a shape with no size" },
        { R"({ "name": "thin", "bone": "b", "shapes": [ { "type": "box", "half_extents": [1, 0, 1] } ] })",
          "$.data.parts[0].shapes[0]", "'thin' has a shape with no size" },
        { R"({ "name": "bare", "bone": "b", "shapes": [] })", "$.data.parts[0].shapes", "'bare' has no shape" },
        { root + "," + part("knee", R"("hangs_from": "root", "joint": { "type": "hinge" },)"),
          "$.data.parts[1].joint.axis", "'knee' names no axis" },
        { root + "," + part("knee", R"("hangs_from": "root", "joint": { "type": "hinge", "axis": [1,0,0], "min": 10, "max": 90 },)"),
          "$.data.parts[1].joint", "'knee'" },
        { part("root", R"("joint": { "type": "hinge", "axis": [1,0,0], "min": -10, "max": 90 },)"),
          "$.data.parts[0].joint", "'root' hangs from nothing" },
        { R"({ "name": "lost", "bone": "", "shapes": [ { "type": "sphere", "radius": 1 } ] })", "$.data.parts[0].bone",
          "'lost' names no bone" },
    };
    Definitions definitions;
    for (const Case& fault : cases)
    {
        const std::string said = definitions.FaultIn(fault.Parts);
        EXPECT_TRUE(said.starts_with(fault.At)) << said << "\nexpected at " << fault.At;
        EXPECT_NE(said.find(fault.Says), std::string::npos) << said << "\nexpected " << fault.Says;
    }
    EXPECT_EQ(definitions.FaultIn(root), "none");
}

TEST(AnatomyData, HoldsAsManyPartsAndShapesAsItSaysAndNoMore)
{
    Definitions definitions;
    constexpr int parts = static_cast<int>(kMostAnatomyParts);
    static_assert(kMostAnatomyParts * 2 == kMostBodyParts);
    EXPECT_EQ(definitions.FaultIn(Chain(parts, 2)), "none");
    EXPECT_NE(definitions.FaultIn(Chain(parts + 1, 1)).find("at most 32"), std::string::npos);
    const std::string over = definitions.FaultIn(Chain(parts - 10, 3));
    EXPECT_NE(over.find("'p21' there are more than 64 shapes"), std::string::npos) << over;
}

TEST(AnatomyData, ARigLoadsTheAnatomyItNames)
{
    Definitions definitions;
    const DataDefinitionStaging rig = definitions.Stage(R"({ "type": "animation.rig", "version": 1, "data": {
        "anatomy": "asset://figure/figure.anatomy.sdata",
        "behaviors": [ "asset://figure/s.behaviors.sdata" ], "slot_maps": [ "asset://figure/s.slots.sdata" ],
        "layers": [ { "name": "anim.layer.base", "idle": "Anim.Idle" } ] } })");
    ASSERT_TRUE(rig.Ok()) << rig.Errors.front().Path << " " << rig.Errors.front().Message;
    EXPECT_EQ(std::static_pointer_cast<const AnimRigData>(rig.Value)->AnatomyPath, kBase);
    EXPECT_NE(std::ranges::find(rig.Dependencies, AssetRef{ AssetType::Data, std::string(kBase) }),
              rig.Dependencies.end());
}
