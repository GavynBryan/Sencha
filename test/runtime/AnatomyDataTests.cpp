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

// A pelvis, two legs, a chest and a head, with whatever limbs.
std::string WithLimbs(std::string_view limbs)
{
    const auto part = [](std::string_view name, std::string_view from, std::string_view joint) {
        return std::format(R"({{ "name": "{0}", "bone": "{0}", "hangs_from": "{1}", {2}
                               "shapes": [ {{ "type": "sphere", "radius": 0.1 }} ] }})", name, from, joint);
    };
    constexpr std::string_view cone = R"("joint": { "type": "cone", "axis": [0,1,0], "swing": 60 },)";
    constexpr std::string_view hinge = R"("joint": { "type": "hinge", "axis": [1,0,0], "max": 90 },)";
    std::string parts = part("pelvis", "", "");
    for (const std::string side : { "_l", "_r" })
        parts += "," + part("thigh" + side, "pelvis", cone) + "," + part("shin" + side, "thigh" + side, hinge) + ","
               + part("foot" + side, "shin" + side, cone);
    parts += "," + part("chest", "pelvis", cone) + "," + part("collar", "chest", "") + "," + part("head", "collar", cone);
    return Document(std::format(R"({{ "skeleton": "asset://figure/figure.sskel", "parts": [ {} ], "limbs": {} }})", parts,
                                limbs));
}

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

TEST(AnatomyData, AConeThatDoesNotSayIsAsWideEveryWayAndMeasuredFromAWayItsAxisGives)
{
    Definitions definitions;
    const auto anatomy = definitions.Load(WithParts(kTorsoAndArm));
    ASSERT_TRUE(anatomy);
    const AnatomyJoint& arm = anatomy->Parts[1].Joint;
    EXPECT_EQ(arm.SwingAcross, arm.Swing);
    EXPECT_EQ(arm.Toward, PlainTowardOf(arm.Axis));
    EXPECT_NEAR(arm.Toward.Dot(arm.Axis), 0.0f, 1e-6f);
}

TEST(AnatomyData, AnOvalConeLeansItsSwingTowardTheWayItSaysAndLessAcross)
{
    Definitions definitions;
    std::string parts(kTorsoAndArm);
    parts.replace(parts.find(R"("swing": 60)"), 11, R"("swing": 60, "swing_across": 25, "toward": [0, 5, -2])");
    const auto anatomy = definitions.Load(WithParts(parts));
    ASSERT_TRUE(anatomy);
    const AnatomyJoint& arm = anatomy->Parts[1].Joint;
    EXPECT_FLOAT_EQ(arm.Swing, ToRadians(60.0f));
    EXPECT_FLOAT_EQ(arm.SwingAcross, ToRadians(25.0f));
    EXPECT_LT((arm.Toward - Vec3d(0.0f, 0.0f, -1.0f)).Magnitude(), 1e-5f) << "what of it is square to the axis";
}

TEST(AnatomyData, AVariantTurnsAndNarrowsAnInheritedConeWithoutSayingTheRest)
{
    Definitions definitions;
    definitions.Base = *JsonParse(WithParts(kTorsoAndArm));
    const auto stiff = definitions.Load(Document(
        R"({ "parts": { "arm": { "joint": { "swing_across": 10, "toward": [0, 0, 1] } } } })",
        std::format(R"("extends": "{}",)", kBase)));
    ASSERT_TRUE(stiff);
    const AnatomyJoint& arm = stiff->Parts[1].Joint;
    EXPECT_FLOAT_EQ(arm.Swing, ToRadians(60.0f));
    EXPECT_FLOAT_EQ(arm.SwingAcross, ToRadians(10.0f));
    EXPECT_EQ(arm.Toward, Vec3d(0.0f, 0.0f, 1.0f));
    EXPECT_FLOAT_EQ(arm.MaxTurn, ToRadians(45.0f));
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
        { root + "," + part("other", ""), "$.data.parts[1].hangs_from", "'other' hangs from nothing, as 'root' does" },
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
        { root + "," + part("hip", R"("hangs_from": "root", "joint": { "type": "cone", "axis": [1,0,0], "swing": 9, "toward": [-2,0,0] },)"),
          "$.data.parts[1].joint.toward", "'hip' has a cone that leans toward its own axis" },
        { root + "," + part("hip", R"("hangs_from": "root", "joint": { "type": "cone", "axis": [1,0,0], "swing": 9, "swing_across": 181 },)"),
          "$.data.parts[1].joint", "'hip' has a joint that cannot be made" },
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

TEST(AnatomyData, ALimbNamesItsTipAndTurnsTheNearestJointsThatWillDo)
{
    Definitions definitions;
    const auto anatomy = definitions.Load(WithLimbs(R"([
        { "name": "leg_l", "tip": "foot_l", "does": "plants", "when": [ { "fact": "grounded" } ] },
        { "name": "leg_r", "tip": "foot_r", "from": "thigh_r", "does": "reaches" },
        { "name": "head", "tip": "head", "from": "chest", "does": "looks" } ])"));
    ASSERT_TRUE(anatomy);
    ASSERT_EQ(anatomy->Limbs.size(), 3u);
    const auto parts = [&](std::size_t limb) { return PartsOfLimb(*anatomy, anatomy->Limbs[limb]); };
    const auto bends = [&](std::size_t limb) { return BendsOfLimb(*anatomy, anatomy->Limbs[limb], parts(limb)); };
    using Parts = std::vector<std::uint16_t>;
    EXPECT_EQ(anatomy->Limbs[0].Does, AnatomyLimbUse::Plants);
    EXPECT_EQ(anatomy->Limbs[0].When.Rows.size(), 1u);
    EXPECT_EQ(parts(0), (Parts{ 1, 2, 3 }));
    EXPECT_EQ(bends(0), (Parts{ 1, 2 })) << "the foot is put somewhere, and does not put itself there";
    EXPECT_EQ(anatomy->Limbs[1].Does, AnatomyLimbUse::Reaches);
    EXPECT_EQ(parts(1), (Parts{ 4, 5, 6 }));
    EXPECT_EQ(anatomy->Limbs[2].Does, AnatomyLimbUse::Looks);
    EXPECT_EQ(parts(2), (Parts{ 7, 8, 9 }));
    EXPECT_EQ(bends(2), (Parts{ 7, 9 })) << "the stiff collar is carried";
    AnatomyLimb head = anatomy->Limbs[2];
    head.From.clear();
    EXPECT_EQ(PartsOfLimb(*anatomy, head), (Parts{ 9 }));
}

TEST(AnatomyData, AVariantChangesOneLimbByItsName)
{
    Definitions definitions;
    definitions.Base = *JsonParse(WithLimbs(R"([ { "name": "leg", "tip": "foot_l", "does": "plants" },
                                                 { "name": "head", "tip": "head", "does": "looks" } ])"));
    const auto other = definitions.Load(Document(
        R"({ "limbs": { "head": { "from": "chest" }, "leg": null, "arm": { "tip": "foot_r", "does": "reaches" } } })",
        std::format(R"("extends": "{}",)", kBase)));
    ASSERT_TRUE(other);
    ASSERT_EQ(other->Limbs.size(), 2u);
    EXPECT_EQ(other->Limbs[0].Name, "head");
    EXPECT_EQ(other->Limbs[0].Does, AnatomyLimbUse::Looks);
    EXPECT_EQ(other->Limbs[0].From, "chest");
    EXPECT_EQ(other->Limbs[1].Name, "arm");
}

TEST(AnatomyData, AFaultNamesTheLimb)
{
    struct Case
    {
        const char* Limbs;
        const char* At;
        const char* Says;
    };
    const Case cases[] = {
        { R"([ { "name": "leg", "tip": "hoof", "does": "plants" } ])", "$.data.limbs[0].tip",
          "'leg' has 'hoof' for its tip, which is not a part" },
        { R"([ { "name": "leg", "tip": "foot_l", "from": "hip", "does": "plants" } ])", "$.data.limbs[0].from",
          "'leg' turns from 'hip', which is not a part" },
        { R"([ { "name": "leg", "tip": "foot_l", "from": "thigh_r", "does": "plants" } ])", "$.data.limbs[0].from",
          "turns from 'thigh_r', and its tip 'foot_l' does not hang from that" },
        { R"([ { "name": "leg", "tip": "foot_l", "from": "shin_l", "does": "plants" } ])", "$.data.limbs[0].from",
          "plants and bends once above its tip" },
        { R"([ { "name": "arm", "tip": "collar", "does": "reaches" } ])", "$.data.limbs[0].from",
          "reaches and bends once above its tip" },
        { R"([ { "name": "leg", "tip": "foot_l", "from": "pelvis", "does": "plants" } ])", "$.data.limbs[0].from",
          "starts at 'pelvis', which hangs from nothing" },
        { R"([ { "name": "eye", "tip": "pelvis", "does": "looks" } ])", "$.data.limbs[0].from",
          "looks, and no part of it has a joint that turns" },
        { R"([ { "name": "a", "tip": "head", "does": "looks" }, { "name": "b", "tip": "head", "from": "chest", "does": "looks" } ])",
          "$.data.limbs[1].from", "'b' moves 'head', as the limb 'a' does already" },
        { R"([ { "name": "tail", "tip": "head", "does": "drags" } ])", "$.data.limbs[0].does", "drags" },
        { R"([ { "name": "a", "tip": "head", "does": "looks" }, { "name": "a", "tip": "foot_l", "does": "plants" } ])",
          "$.data.limbs", "a" },
        { R"([ { "name": "head", "tip": "head", "does": "looks", "when": [ { "elapsed": true } ] } ])",
          "$.data.limbs[0].when[0]", "" },
    };
    Definitions definitions;
    for (const Case& fault : cases)
    {
        const DataDefinitionStaging staged = definitions.Stage(WithLimbs(fault.Limbs));
        ASSERT_FALSE(staged.Ok()) << fault.Limbs;
        const std::string said = staged.Errors.front().Path + " " + staged.Errors.front().Message;
        EXPECT_TRUE(said.starts_with(fault.At)) << said << "\nexpected at " << fault.At;
        EXPECT_NE(said.find(fault.Says), std::string::npos) << said << "\nexpected " << fault.Says;
    }
}

TEST(AnatomyData, HoldsAsManyLimbsAsItSaysAndNoMore)
{
    AnatomyData body{ .SkeletonPath = "asset://figure/figure.sskel" };
    const auto grow = [&](std::size_t limb) {
        body.Parts.push_back({ .Name = std::format("p{}", limb), .Bone = "b",
                               .HangsFrom = static_cast<std::int16_t>(limb == 0 ? kHangsFromNothing : 0),
                               .Joint = {}, .Shapes = { { .Shape = CollisionShape::MakeSphere(0.1f), .Region = {} } } });
        if (limb > 0)
        {
            body.Parts.back().Joint = { .Kind = AnatomyJointKind::Cone, .Swing = 1.0f, .SwingAcross = 1.0f };
            body.Limbs.push_back({ .Name = body.Parts.back().Name, .Does = AnatomyLimbUse::Looks,
                                   .Tip = body.Parts.back().Name });
        }
    };
    for (std::size_t limb = 0; limb <= kMostAnatomyLimbs; ++limb)
        grow(limb);
    EXPECT_TRUE(FaultsOf(body).empty());
    grow(kMostAnatomyLimbs + 1);
    const std::vector<AnatomyFault> faults = FaultsOf(body);
    ASSERT_EQ(faults.size(), 1u);
    EXPECT_EQ(faults[0].Text, "It has 13 limbs, and a body has at most 12.");
}

TEST(AnatomyData, EverythingWrongIsSaidOfItsPartAndABodyWithNothingWrongIsTheOneThatLoads)
{
    const auto part = [](const char* name, std::int16_t from) {
        return AnatomyPart{ .Name = name, .Bone = "b", .HangsFrom = from, .Joint = {},
                            .Shapes = { { .Shape = CollisionShape::MakeSphere(0.1f), .Region = {} } } };
    };
    AnatomyData body{ .SkeletonPath = "asset://figure/figure.sskel",
                      .Parts = { part("root", kHangsFromNothing), part("arm", 0), part("hand", 1), part("leg", 0) } };
    EXPECT_TRUE(FaultsOf(body).empty());

    body.Parts[1].Joint = { .Kind = AnatomyJointKind::Hinge };
    body.Parts[2].Shapes[0].Region = "a..b";
    body.Parts[3].HangsFrom = 3;
    body.Mass = 0.0f;
    const std::vector<AnatomyFault> faults = FaultsOf(body);
    ASSERT_EQ(faults.size(), 4u);
    EXPECT_EQ(faults[0].Kind, AnatomyFaultKind::Weight);
    EXPECT_EQ(faults[0].Part, std::nullopt);
    EXPECT_EQ(faults[1].Kind, AnatomyFaultKind::Joint);
    EXPECT_EQ(faults[1].Part, 1u);
    EXPECT_EQ(faults[1].Field, "$.data.parts[1].joint");
    EXPECT_EQ(faults[2].Kind, AnatomyFaultKind::Region);
    EXPECT_EQ(faults[2].Part, 2u);
    EXPECT_EQ(faults[3].Kind, AnatomyFaultKind::Ring);
    EXPECT_EQ(faults[3].Part, 3u);
    EXPECT_EQ(faults[3].Text, "hangs from itself, through the parts between");

    const std::vector<AnatomyFault> none = FaultsOf({});
    ASSERT_EQ(none.size(), 2u);
    EXPECT_EQ(none[0].Kind, AnatomyFaultKind::Skeleton);
    EXPECT_EQ(none[1].Kind, AnatomyFaultKind::NoParts);
}

TEST(AnatomyData, WhatNoSchemaHasCheckedReadsAsWhatItSaysAndNothingForTheRest)
{
    const auto part = [](std::string_view with) {
        return std::format(R"({{ "skeleton": "s", "parts": [ {{ "name": "a", "bone": "b", {} }} ] }})", with);
    };
    const auto shape = [&](std::string_view with) {
        return part(std::format(R"("shapes": [ {{ "type": "box", {} }} ])", with));
    };
    const std::string malformed[] = {
        shape(R"("center": [])"),
        shape(R"("center": [1])"),
        shape(R"("center": [1, 2])"),
        shape(R"("center": [1, 2, 3, 4])"),
        shape(R"("center": [1, "2", 3])"),
        shape(R"("center": "1 2 3")"),
        shape(R"("center": { "x": 1 })"),
        shape(R"("half_extents": [1, null, 1], "rotation": ["left"])"),
        shape(R"("radius": "wide", "half_height": [1], "region": 7)"),
        part(R"("shapes": [ 1, "box", null, [] ])"),
        part(R"("shapes": { "0": {} })"),
        part(R"("shapes": [], "joint": "hinge")"),
        part(R"("shapes": [], "joint": { "type": 3, "axis": [1, 0], "min": "none", "max": null, "swing": {} })"),
        part(R"("shapes": [], "hangs_from": 0)"),
        part(R"("shapes": [], "hangs_from": [ "a" ])"),
    };
    for (const std::string& text : malformed)
    {
        SCOPED_TRACE(text);
        const AnatomyData anatomy = ReadAnatomy(*JsonParse(text));
        ASSERT_EQ(anatomy.Parts.size(), 1u);
        EXPECT_EQ(anatomy.Parts[0].Name, "a");
        EXPECT_EQ(anatomy.Parts[0].HangsFrom, kHangsFromNothing);
        EXPECT_EQ(anatomy.Parts[0].Joint.Kind, AnatomyJointKind::Stiff);
        for (const AnatomyShape& read : anatomy.Parts[0].Shapes)
        {
            EXPECT_EQ(read.Shape.Center, Vec3d::Zero());
            EXPECT_EQ(read.Shape.HalfExtents, Vec3d::Zero());
            EXPECT_EQ(read.Shape.Radius, 0.0f);
        }
    }
    for (const char* axis : { "[]", "[1, 0]", R"([1, "0", 0])", R"("up")", "1" })
    {
        SCOPED_TRACE(axis);
        const AnatomyData anatomy =
            ReadAnatomy(*JsonParse(part(std::format(R"("joint": {{ "type": "hinge", "axis": {} }})", axis))));
        EXPECT_EQ(anatomy.Parts[0].Joint.Kind, AnatomyJointKind::Hinge);
        EXPECT_EQ(anatomy.Parts[0].Joint.Axis, Vec3d::Zero()) << "which the loader refuses by the part's name";
    }
    for (const char* text : { "null", "7", "[]", R"("anatomy")", R"({ "parts": "none" })", R"({ "mass": "heavy" })" })
    {
        SCOPED_TRACE(text);
        const AnatomyData anatomy = ReadAnatomy(*JsonParse(text));
        EXPECT_TRUE(anatomy.Parts.empty());
        EXPECT_EQ(anatomy.Mass, AnatomyData{}.Mass);
    }
    const AnatomyData unnamed = ReadAnatomy(*JsonParse(R"({ "parts": [ null, 3, {}, { "name": "a", "hangs_from": "" } ] })"));
    ASSERT_EQ(unnamed.Parts.size(), 4u);
    for (const AnatomyPart& one : unnamed.Parts)
        EXPECT_EQ(one.HangsFrom, kHangsFromNothing) << "a part without a name is not what the others hang from";
}

TEST(AnatomyData, HoldsAsManyPartsAndShapesAsItSaysAndNoMore)
{
    Definitions definitions;
    constexpr int parts = static_cast<int>(kMostAnatomyParts);
    static_assert(kMostAnatomyParts * 2 == kMostBodyParts);
    EXPECT_EQ(definitions.FaultIn(Chain(parts, 2)), "none");
    EXPECT_NE(definitions.FaultIn(Chain(parts + 1, 1)).find("at most 32"), std::string::npos);
    const std::string over = definitions.FaultIn(Chain(parts - 10, 3));
    EXPECT_NE(over.find("It has 66 shapes, and a body has at most 64."), std::string::npos) << over;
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
