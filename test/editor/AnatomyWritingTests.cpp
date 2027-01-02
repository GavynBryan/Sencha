// A changed body written into its document: only what changed, beside what else is written there, and in a variant as
// a patch over what it extends.

#include "AnimationTestProject.h"
#include "../support/EditorDocumentsFixture.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyCones.h"
#include "authoring/AnatomyRefusal.h"
#include "authoring/AnatomyWriting.h"
#include "data/DataDocumentSet.h"

#include <core/json/JsonFormat.h>
#include <math/Angle.h>

#include <gtest/gtest.h>

#include <string>

namespace
{
constexpr const char* kBody = "asset://man.anatomy.sdata";
constexpr const char* kVariant = "asset://ogre.anatomy.sdata";

constexpr std::string_view kBodyText = R"({ "id": "00000000000000a1", "type": "anatomy", "version": 1, "data": {
    "skeleton": "asset://man.sskel", "mass": 80,
    "parts": [
        { "name": "pelvis", "bone": "hips", "shapes": [ { "type": "sphere", "radius": 0.2 } ] },
        { "name": "thigh_l", "bone": "thigh", "hangs_from": "pelvis", "region": "Body.Leg",
          "shapes": [ { "type": "capsule", "radius": 0.08, "half_height": 0.1, "center": [0, 0.2, 0] },
                      { "type": "sphere", "radius": 0.05 } ],
          "joint": { "type": "cone", "axis": [0, 1, 0], "swing": 60, "min": -20, "max": 20 } } ] } })";
constexpr std::string_view kVariantText = R"({ "id": "00000000000000a2", "type": "anatomy", "version": 1,
    "extends": "asset://man.anatomy.sdata", "data": {} })";

class AnatomyWritingTest : public ::testing::Test
{
protected:
    AnatomyWritingTest()
        : Project("sencha_anatomy_writing")
        , Documents(*Project.Assets)
        , Set(Documents.Store, { .ContentRoot = Project.Root, .Subtypes = { std::string(kAnatomyType) } })
    {
        Project.Write("man.anatomy.sdata", kBodyText);
        Project.Write("ogre.anatomy.sdata", kVariantText);
        (void)ScanAssetsDirectory(Project.Root.generic_string(), Project.Assets->Registry, Project.Assets->Assets.Kinds());
    }

    ~AnatomyWritingTest() override { Documents.Sources.DiscardAll(); }

    DataDocument& Open(const char* path)
    {
        std::string error;
        DataDocument* document = Set.OpenOrFocus(path, error);
        EXPECT_NE(document, nullptr) << error;
        return *document;
    }

    template <typename Edit>
    AnatomyData Changed(DataDocument& document, Edit edit)
    {
        const AnatomyData before = ReadAnatomy(document.ComposedData());
        AnatomyData after = before;
        edit(after);
        AnatomyWriting writing(document, *Documents.Store.SchemaOf(document));
        writing.Change(before, after);
        Set.ApplyEdit(document, std::move(writing).TakeRoot(), DataEdit::Step);
        return ReadAnatomy(document.ComposedData());
    }

    AnimationTestProject Project;
    EditorDocuments Documents;
    DataDocumentSet Set;
};
} // namespace

TEST_F(AnatomyWritingTest, OneChangedShapeLeavesEverythingElseAsItWasWritten)
{
    DataDocument& document = Open(kBody);
    const std::string before = JsonFormat(document.Root());
    const AnatomyData body = Changed(document, [](AnatomyData& after) {
        after.Parts[1].Shapes[0].Shape.Radius = 0.0912345f;
    });
    EXPECT_FLOAT_EQ(body.Parts[1].Shapes[0].Shape.Radius, 0.091f) << "to a millimetre";
    EXPECT_FLOAT_EQ(body.Parts[1].Shapes[1].Shape.Radius, 0.05f);
    document.Undo();
    EXPECT_EQ(JsonFormat(document.Root()), before) << "one step";
}

TEST_F(AnatomyWritingTest, APartAddedAndAPartRemovedReadBackAsTheyWere)
{
    DataDocument& document = Open(kBody);
    AnatomyData body = Changed(document, [](AnatomyData& after) {
        after.Parts.push_back({ .Name = "shin_l", .Bone = "shin", .HangsFrom = 1,
                                .Joint = { .Kind = AnatomyJointKind::Hinge, .Axis = Vec3d(1.0f, 0.0f, 0.0f), .MaxTurn = 2.0f },
                                .Shapes = { { .Shape = { .Type = CollisionShapeType::Capsule, .Radius = 0.05f, .HalfHeight = 0.1f }, .Region = {} } } });
    });
    ASSERT_EQ(body.Parts.size(), 3u);
    EXPECT_EQ(body.Parts[2].HangsFrom, 1);
    EXPECT_NEAR(body.Parts[2].Joint.MaxTurn, 2.0f, 0.001f);
    EXPECT_TRUE(document.IsSemanticallyValid());

    body = Changed(document, [](AnatomyData& after) { after = WithoutPart(std::move(after), 1); });
    ASSERT_EQ(body.Parts.size(), 2u);
    EXPECT_EQ(body.Parts[1].Name, "shin_l");
    EXPECT_EQ(body.Parts[1].HangsFrom, 0);
}

TEST_F(AnatomyWritingTest, AVariantKeepsOnlyWhatDiffersFromWhatItExtends)
{
    DataDocument& variant = Open(kVariant);
    const AnatomyData body = Changed(variant, [](AnatomyData& after) {
        after.Parts[1].Joint.Swing = 1.0f;
    });
    EXPECT_NEAR(body.Parts[1].Joint.Swing, 1.0f, 0.001f);
    EXPECT_EQ(body.Parts.size(), 2u);

    const JsonValue& data = *variant.Data();
    EXPECT_NE(variant.Root().Find("extends"), nullptr);
    EXPECT_EQ(data.Find("skeleton"), nullptr);
    const JsonValue* parts = data.Find("parts");
    ASSERT_TRUE(parts != nullptr && parts->IsObject());
    EXPECT_EQ(parts->AsObject().size(), 1u);
    const JsonValue* thigh = parts->Find("thigh_l");
    ASSERT_NE(thigh, nullptr);
    EXPECT_NE(thigh->Find("joint"), nullptr);
    EXPECT_EQ(thigh->Find("shapes"), nullptr);
    EXPECT_EQ(thigh->Find("bone"), nullptr);
}

TEST_F(AnatomyWritingTest, AnOvalConeSaysHowItIsWideAndARoundOneDoesNot)
{
    DataDocument& document = Open(kBody);
    const auto joint = [&]() -> const JsonValue& {
        return *document.ComposedData().Find("parts")->AsArray()[1].Find("joint");
    };
    AnatomyData body = Changed(document, [](AnatomyData& after) {
        after.Parts[1].Joint.SwingAcross = ToRadians(20.04f);
        SetOvalTurn(after.Parts[1].Joint, ToRadians(90.0f));
    });
    EXPECT_NEAR(ToDegrees(body.Parts[1].Joint.SwingAcross), 20.0f, 0.001f);
    EXPECT_NEAR(ToDegrees(OvalTurnOf(body.Parts[1].Joint)), 90.0f, 0.1f);
    EXPECT_TRUE(document.IsSemanticallyValid());

    body = Changed(document, [](AnatomyData& after) {
        after.Parts[1].Joint.SwingAcross = after.Parts[1].Joint.Swing;
    });
    EXPECT_TRUE(IsRound(body.Parts[1].Joint));
    EXPECT_EQ(joint().Find("swing_across"), nullptr);
    EXPECT_EQ(joint().Find("toward"), nullptr);
}

TEST_F(AnatomyWritingTest, AVariantsRoundConeIsRoundOverAnOvalItInherits)
{
    DataDocument& document = Open(kBody);
    (void)Changed(document, [](AnatomyData& after) { after.Parts[1].Joint.SwingAcross = 0.3f; });
    ASSERT_TRUE(document.Save());
    DataDocument& variant = Open(kVariant);
    ASSERT_NEAR(ReadAnatomy(variant.ComposedData()).Parts[1].Joint.SwingAcross, 0.3f, 0.001f);
    const AnatomyData body = Changed(variant, [](AnatomyData& after) {
        after.Parts[1].Joint.SwingAcross = after.Parts[1].Joint.Swing;
    });
    EXPECT_TRUE(IsRound(body.Parts[1].Joint));
}

TEST_F(AnatomyWritingTest, AVariantCanDropAnInheritedPartAndAddItsOwn)
{
    DataDocument& variant = Open(kVariant);
    const AnatomyData body = Changed(variant, [](AnatomyData& after) {
        after = WithoutPart(std::move(after), 1);
        after.Parts.push_back({ .Name = "tail", .Bone = "tail", .HangsFrom = 0, .Joint = {},
                                .Shapes = { { .Shape = { .Type = CollisionShapeType::Sphere, .Radius = 0.1f }, .Region = {} } } });
    });
    ASSERT_EQ(body.Parts.size(), 2u);
    EXPECT_EQ(body.Parts[1].Name, "tail");
    EXPECT_EQ(body.Parts[1].HangsFrom, 0);
    const JsonValue* parts = variant.Data()->Find("parts");
    ASSERT_TRUE(parts != nullptr && parts->IsObject());
    ASSERT_NE(parts->Find("thigh_l"), nullptr);
    EXPECT_TRUE(parts->Find("thigh_l")->IsNull());
    EXPECT_TRUE(variant.IsSemanticallyValid());
}

TEST_F(AnatomyWritingTest, ARenamedPartKeepsWhatHangsFromIt)
{
    DataDocument& document = Open(kBody);
    AnatomyWriting writing(document, *Documents.Store.SchemaOf(document));
    EXPECT_FALSE(writing.Rename("pelvis", "thigh_l"));
    ASSERT_TRUE(writing.Rename("pelvis", "hips"));
    Set.ApplyEdit(document, std::move(writing).TakeRoot(), DataEdit::Step);
    const AnatomyData body = ReadAnatomy(document.ComposedData());
    EXPECT_EQ(body.Parts[0].Name, "hips");
    EXPECT_EQ(body.Parts[1].HangsFrom, 0);
}

TEST_F(AnatomyWritingTest, ALimbFollowsAPartToItsNewNameAndItsRefusalIsSaid)
{
    std::string text(kBodyText);
    text.replace(text.rfind("] } }"), 5, R"(,
        { "name": "shin_l", "bone": "shin", "hangs_from": "thigh_l", "shapes": [ { "type": "sphere", "radius": 0.05 } ] } ],
        "limbs": [ { "name": "gaze", "tip": "shin_l", "from": "thigh_l", "does": "looks" } ] } })");
    Project.Write("man.anatomy.sdata", text);
    DataDocument& document = Open(kBody);
    AnatomyWriting writing(document, *Documents.Store.SchemaOf(document));
    ASSERT_TRUE(writing.Rename("thigh_l", "haunch"));
    ASSERT_TRUE(writing.Rename("shin_l", "tail"));
    Set.ApplyEdit(document, std::move(writing).TakeRoot(), DataEdit::Step);
    const AnatomyData body = ReadAnatomy(document.ComposedData());
    EXPECT_EQ(body.Limbs[0].From, "haunch");
    EXPECT_EQ(body.Limbs[0].Tip, "tail");
    EXPECT_TRUE(document.IsSemanticallyValid());

    AnatomyData without = body;
    without.Parts.pop_back();
    EXPECT_NE(WhyRefused(body, without).find("The limb 'gaze' has 'tail' for its tip"), std::string::npos);
}

TEST_F(AnatomyWritingTest, TheWeightIsWrittenToATenth)
{
    DataDocument& document = Open(kBody);
    AnatomyWriting writing(document, *Documents.Store.SchemaOf(document));
    writing.SetMass(92.04f);
    Set.ApplyEdit(document, std::move(writing).TakeRoot(), DataEdit::Step);
    EXPECT_FLOAT_EQ(ReadAnatomy(document.ComposedData()).Mass, 92.0f);
}

TEST_F(AnatomyWritingTest, WhatAPartsShapesCountAsIsSaidOnceAndOnlyWhereOneDiffersOnTheShape)
{
    for (const char* path : { kBody, kVariant })
    {
        SCOPED_TRACE(path);
        DataDocument& document = Open(path);
        const auto regions = [&](const char* first, const char* second) {
            const AnatomyData body = Changed(document, [&](AnatomyData& after) {
                after.Parts[1].Shapes[0].Region = first;
                after.Parts[1].Shapes[1].Region = second;
            });
            EXPECT_EQ(body.Parts[1].Shapes[0].Region, first);
            EXPECT_EQ(body.Parts[1].Shapes[1].Region, second);
            EXPECT_TRUE(document.IsSemanticallyValid());
            const JsonValue& part = document.ComposedData().Find("parts")->AsArray()[1];
            return std::string(part.TextOr("region", "-")) + " "
                 + std::string(part.Find("shapes")->AsArray()[0].TextOr("region", "-")) + " "
                 + std::string(part.Find("shapes")->AsArray()[1].TextOr("region", "-"));
        };
        EXPECT_EQ(regions("Body.Leg", "Body.Back"), "Body.Leg - Body.Back");
        EXPECT_EQ(regions("Body.Head", "Body.Back"), "Body.Head - Body.Back");
        EXPECT_EQ(regions("", "Body.Back"), "- - Body.Back");
        EXPECT_EQ(regions("Body.Leg", "Body.Leg"), "Body.Leg - -");
        EXPECT_EQ(regions("", ""), "- - -") << "never an empty one, which no document may hold";
        while (document.IsDirty())
            document.Undo();
    }
}

TEST_F(AnatomyWritingTest, AVariantThatChangesOnlyWhatAPartCountsAsStatesNoShapes)
{
    DataDocument& variant = Open(kVariant);
    (void)Changed(variant, [](AnatomyData& after) {
        for (AnatomyShape& shape : after.Parts[1].Shapes)
            shape.Region = "Body.Head";
    });
    const JsonValue* thigh = variant.Data()->Find("parts")->Find("thigh_l");
    ASSERT_NE(thigh, nullptr);
    EXPECT_EQ(thigh->TextOr("region"), "Body.Head");
    EXPECT_EQ(thigh->Find("shapes"), nullptr);
}
