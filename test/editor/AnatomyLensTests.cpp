// A rig given its first anatomy, and that anatomy worked on from its card: files made and put away by one undo, parts
// changed by hand left alone, a variant that stays a patch, and the most a body can hold.

#include "AnatomyStudio.h"

#include "authoring/AnatomyLens.h"
#include "authoring/AnatomyProblems.h"
#include "authoring/AnatomyRegions.h"
#include "authoring/AnimationRigDocumentEdits.h"

#include <algorithm>
#include <string>

namespace
{
struct AnatomyLensTest : ::testing::Test, AnatomyStudio
{
    AnatomyLensTest() : AnatomyStudio("sencha_anatomy_lens") {}

    [[nodiscard]] std::string NamedInRig() const { return Workspace->Rig.Data()->AnatomyPath; }
    [[nodiscard]] bool IsMade() const
    {
        return std::filesystem::exists(Project.Root / "animation/man/man.anatomy.sdata");
    }
    static const PropertyNode* NodeOf(const std::vector<PropertyNode>& nodes, std::string_view key)
    {
        for (const PropertyNode& node : nodes)
            if (node.Key == key)
                return &node;
            else if (const PropertyNode* found = NodeOf(node.Children, key))
                return found;
        return nullptr;
    }
    std::string TextOf(const IPropertySource& card, std::string_view key)
    {
        const std::vector<PropertyNode> nodes = card.Nodes();
        const PropertyNode* node = NodeOf(nodes, key);
        return node != nullptr ? node->Value : std::string{};
    }
    PropertyEditResult Set(IPropertySource& card, std::string_view key, std::string_view value)
    {
        if (!card.BeginEdit(key))
            return PropertyEditResult::Gone;
        const PropertyEditResult result = card.CommitEdit(key, value);
        Show();
        return result;
    }
};
} // namespace

TEST_F(AnatomyLensTest, TheFirstGhostKeptMakesTheAnatomyBesideItsRigAndOneUndoTakesBothAway)
{
    ASSERT_EQ(NamedInRig(), "");
    ASSERT_FALSE(IsMade());
    EXPECT_EQ(BodyCard->Title(), "No body yet");
    ASSERT_FALSE(Body->Reading().Ghosts.empty());

    EXPECT_TRUE(Tool->Click(PixelOf({ -0.1f, 0.3f, 0.0f })));
    EXPECT_EQ(Body->Editing.Error(), "");
    EXPECT_EQ(NamedInRig(), kAnatomy);
    EXPECT_TRUE(IsMade());
    ASSERT_EQ(Parts().Parts.size(), 2u) << "and the one across from it";
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "shin_l"));
    EXPECT_EQ(Parts().SkeletonPath, kSkeleton);

    Undo();
    EXPECT_EQ(NamedInRig(), "");
    EXPECT_FALSE(IsMade());
    EXPECT_TRUE(Parts().Parts.empty());
    EXPECT_TRUE(Body->Subject.Missing().empty()) << Body->Subject.Missing();

    Documents.Sources.Redo();
    Show();
    EXPECT_EQ(NamedInRig(), kAnatomy);
    EXPECT_TRUE(IsMade());
    EXPECT_EQ(Parts().Parts.size(), 2u);
}

TEST_F(AnatomyLensTest, AnUndoneBodyIsNotWrittenOverByTheNext)
{
    KeepAll();
    Undo();
    KeepAll();
    EXPECT_EQ(NamedInRig(), "asset://animation/man/man.anatomy_2.sdata");
    EXPECT_FALSE(Parts().Parts.empty());
}

TEST_F(AnatomyLensTest, EveryGhostKeptIsAWholeBodyHangingTogether)
{
    KeepAll();
    EXPECT_TRUE(Body->Reading().Ghosts.empty());
    EXPECT_TRUE(Body->Reading().Problems.empty()) << Body->Reading().Problems.front().Text;
    EXPECT_EQ(HeldBy("foot_l"), "shin_l") << "his skeleton hangs it from a control bone";
    EXPECT_TRUE(Body->Reading().HangsAgainstSkeleton(Body->Character(), *PartNamed(Parts(), "foot_l")));
    EXPECT_EQ(TextOf(*BodyCard, "ghosts"), "Every part is kept. Click one to change it.");
}

TEST_F(AnatomyLensTest, ABareLimbClickedIsAPartOfItsOwn)
{
    ASSERT_EQ(BodyCard->BeginEdit("fineness"), true);
    ASSERT_EQ(BodyCard->CommitEdit("fineness", "0"), PropertyEditResult::Applied);
    KeepAll();
    ASSERT_FALSE(PartNamed(Parts(), "finger_l"));
    Body->Take({ .What = AnatomyHit::Kind::Flesh, .Index = PlainBody::IndexOf("finger_l") });
    EXPECT_TRUE(PartNamed(Parts(), "finger_l"));
    EXPECT_TRUE(PartNamed(Parts(), "finger_r"));
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "finger_l"));
}

TEST_F(AnatomyLensTest, TheSliderIsOneUndoAndLeavesAPartChangedByHand)
{
    KeepAll();
    Pick("shin_l");
    Show();
    Drag(*Knob("shape0:radius"), *Knob("shape0:radius", 0.03f));
    const CollisionShape shaped = Part("shin_l").Shapes[0].Shape;
    ASSERT_FALSE(Body->Reading().AsGuessed[*PartNamed(Parts(), "shin_l")]);
    EXPECT_NE(TextOf(*PartCard, "shaped"), "");

    const std::string before = Written();
    ASSERT_TRUE(BodyCard->BeginEdit("fineness"));
    for (const char* step : { "0", "1", "3", "4" })
    {
        ASSERT_EQ(BodyCard->PreviewEdit("fineness", step), PropertyEditResult::Applied) << step;
        EXPECT_EQ(Part("shin_l").Shapes[0].Shape, shaped) << step;
        EXPECT_EQ(Part("shin_r").Shapes.size(), 1u) << step;
    }
    BodyCard->CancelEdit("fineness");
    EXPECT_EQ(Written(), before);
    EXPECT_EQ(Body->Subject.Fineness(), kUsualFineness);

    ASSERT_EQ(Set(*BodyCard, "fineness", "0"), PropertyEditResult::Applied);
    EXPECT_NE(Written(), before);
    EXPECT_EQ(Part("shin_l").Shapes[0].Shape, shaped);
    Undo();
    EXPECT_EQ(Written(), before);
}

TEST_F(AnatomyLensTest, ThePartsGuessComesBackWhenAskedFor)
{
    KeepAll();
    Pick("shin_l");
    Show();
    Drag(*Knob("shape0:radius"), *Knob("shape0:radius", 0.03f));
    ASSERT_NE(TextOf(*PartCard, "shaped"), "");
    EXPECT_EQ(PartCard->Act("shaped", "guess", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_EQ(TextOf(*PartCard, "shaped"), "");
}

TEST_F(AnatomyLensTest, ACardsChangesReachBothSidesAndAreOneUndoEach)
{
    KeepAll();
    Pick("shin_l");
    const auto undoes = [&](std::string_view key, std::string_view value) {
        const std::string before = Written();
        EXPECT_EQ(Set(*PartCard, key, value), PropertyEditResult::Applied) << key;
        const std::string after = Written();
        EXPECT_NE(after, before) << key;
        Undo();
        EXPECT_EQ(Written(), before) << key;
        Documents.Sources.Redo();
        Show();
        EXPECT_EQ(Written(), after) << key;
        Pick(PartNamed(Parts(), "calf_l") ? "calf_l" : "shin_l");
    };
    undoes("name", "Left calf");
    EXPECT_TRUE(PartNamed(Parts(), "calf_l"));
    EXPECT_TRUE(PartNamed(Parts(), "calf_r"));
    EXPECT_EQ(HeldBy("foot_l"), "calf_l") << "what hung from it follows its name";
    undoes("bends", "Cone");
    EXPECT_EQ(Part("calf_r").Joint.Kind, AnatomyJointKind::Cone);
    undoes("shape.radius", "0.09");
    EXPECT_FLOAT_EQ(Part("calf_r").Shapes[0].Shape.Radius, 0.09f);
    undoes("turn.lean", "35");
    EXPECT_NEAR(ToDegrees(Part("calf_r").Joint.Swing), 35.0f, 0.1f);
    undoes("holder", "pelvis");
    EXPECT_EQ(HeldBy("calf_r"), "pelvis");
    EXPECT_EQ(Set(*PartCard, "holder", "foot_l"), PropertyEditResult::Refused);
    EXPECT_EQ(Set(*PartCard, "name", "thigh"), PropertyEditResult::Refused) << "there is a left thigh";
}

TEST_F(AnatomyLensTest, AShapeIsSplitAndRemovedOnBothSidesAsOneUndoEach)
{
    KeepAll();
    Pick("shin_l");
    const std::string whole = Written();
    const CollisionShape one = Part("shin_l").Shapes[0].Shape;
    EXPECT_EQ(PartCard->Act("shape", "remove", {}), PropertyEditResult::Gone) << "a part has one at the least";
    ASSERT_EQ(PartCard->Act("split", "split", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Part("shin_l").Shapes.size(), 2u);
    ASSERT_EQ(Part("shin_r").Shapes.size(), 2u);
    for (const AnatomyShape& half : Part("shin_l").Shapes)
        EXPECT_LT(half.Shape.HalfHeight, one.HalfHeight);
    EXPECT_GT((Part("shin_l").Shapes[0].Shape.Center - Part("shin_l").Shapes[1].Shape.Center).Magnitude(), 0.1f)
        << "each on its own half of the limb";
    EXPECT_FALSE(Body->Reading().AsGuessed[*Body->PickedPart()]);

    EXPECT_EQ(Set(*PartCard, "region", "Nothing in particular"), PropertyEditResult::Applied);
    const std::string split = Written();
    ASSERT_EQ(PartCard->Act("shape", "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Part("shin_l").Shapes.size(), 1u);
    EXPECT_EQ(Part("shin_r").Shapes.size(), 1u);
    Undo();
    EXPECT_EQ(Written(), split);
    while (Written() != whole && Documents.Sources.CanUndo())
        Undo();
    EXPECT_EQ(Written(), whole);
}

TEST_F(AnatomyLensTest, ABodyHoldsNoMoreThanTheMostShapes)
{
    KeepAll();
    Pick("head");
    Body->Editing.Step(ChangePart(Body->Character(), Parts(), *Body->PickedPart(), [&](AnatomyPart& head) {
        while (head.Shapes.size() + Parts().Parts.size() < kMostBodyParts)
            head.Shapes.push_back(AnatomyShape(head.Shapes.front()));
    }, AnatomySides::One));
    ASSERT_EQ(ShapeCount(Parts()), kMostBodyParts - 1);
    const auto offers = [&] {
        const std::vector<PropertyNode> nodes = PartCard->Nodes();
        return std::ranges::find(nodes, "split", &PropertyNode::Key) != nodes.end();
    };
    Pick("shin_l");
    EXPECT_FALSE(offers()) << "both shins would have to be split";
    (void)PartCard->Act("split", "split", {});
    EXPECT_EQ(ShapeCount(Parts()), kMostBodyParts - 1);
    Pick("head");
    EXPECT_TRUE(offers());
    EXPECT_EQ(PartCard->Act("split", "split", {}), PropertyEditResult::Applied);
    EXPECT_EQ(ShapeCount(Parts()), kMostBodyParts);
    EXPECT_FALSE(offers());
}

TEST_F(AnatomyLensTest, TheWeightIsTheWholeBodys)
{
    KeepAll();
    EXPECT_EQ(Set(*BodyCard, "weight", "92.5"), PropertyEditResult::Applied);
    EXPECT_FLOAT_EQ(Parts().Mass, 92.5f);
    EXPECT_EQ(Set(*BodyCard, "weight", "light"), PropertyEditResult::Refused);
    EXPECT_EQ(Set(*BodyCard, "weight", "-1"), PropertyEditResult::Applied);
    EXPECT_GT(Parts().Mass, 0.0f);
}

TEST_F(AnatomyLensTest, AProblemIsSaidOnItsPartAndOnBothCards)
{
    KeepAll();
    Pick("shin_l");
    ASSERT_EQ(Set(*PartCard, "turn.max", "20"), PropertyEditResult::Applied);
    ASSERT_EQ(Set(*PartCard, "turn.min", "-20"), PropertyEditResult::Applied);
    const std::string said = "The left shin's clips bend it 40\xC2\xB0 past its limit.";
    EXPECT_EQ(TextOf(*PartCard, "problem"), said);
    EXPECT_EQ(TextOf(*BodyCard, "problem.0"), said);
    const AnimationStageMarks marks = Show();
    EXPECT_TRUE(std::ranges::any_of(marks.Labels, [&](const PictureLabel& label) {
        return label.Warns && label.Text == "Clips bend it 40\xC2\xB0 past its limit";
    }));
    Body->Pick(std::nullopt);
    EXPECT_EQ(BodyCard->Act("problem.0", "show", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "shin_l"));
}

TEST_F(AnatomyLensTest, AVariantsBodyIsWrittenAsAPatchOverWhatItExtends)
{
    KeepAll();
    std::string error;
    EXPECT_EQ(Documents.Sources.Save(Workspace->Documents.RefOf(*Body->Subject.Document())).Error, "");
    Project.Write("animation/man/ogre.anatomy.sdata", R"({ "id": "00000000000000b7", "type": "anatomy", "version": 1,
        "extends": "asset://animation/man/man.anatomy.sdata", "data": {} })");
    (void)ScanAssetsDirectory(Project.Root.generic_string(), Project.Assets->Registry, Project.Assets->Assets.Kinds());
    ASSERT_TRUE(EditAnimationRig(Workspace->Documents, kRig, [](JsonValue& root) {
        *root.Find("data")->Find("anatomy") = "asset://animation/man/ogre.anatomy.sdata";
        return true;
    }, error)) << error;
    Show();
    ASSERT_NE(Body->Subject.Document(), nullptr);
    ASSERT_EQ(Body->Subject.Document()->VirtualPath(), "asset://animation/man/ogre.anatomy.sdata");
    const std::size_t inherited = Parts().Parts.size();

    Pick("shin_l");
    Show();
    Drag(*Knob("shape0:radius"), *Knob("shape0:radius", 0.03f));
    EXPECT_EQ(Set(*PartCard, "bends", "Cone"), PropertyEditResult::Applied);
    Pick("head");
    Body->RemovePicked();
    Show();
    EXPECT_EQ(Parts().Parts.size(), inherited - 1);

    const JsonValue& patch = *Body->Subject.Document()->Root().Find("data");
    ASSERT_NE(patch.Find("parts"), nullptr);
    ASSERT_TRUE(patch.Find("parts")->IsObject()) << "a patch, keyed by name, not a list";
    EXPECT_EQ(patch.Find("parts")->Size(), 3u) << JsonFormat(patch);
    EXPECT_TRUE(patch.Find("parts")->Find("head")->IsNull());
    EXPECT_NE(patch.Find("parts")->Find("shin_l"), nullptr);
    EXPECT_NE(patch.Find("parts")->Find("shin_r"), nullptr);
    EXPECT_EQ(patch.Find("skeleton"), nullptr);
}

TEST_F(AnatomyLensTest, ABodyHoldsNoMoreThanTheMostPartsAndSaysSo)
{
    KeepAll();
    AnatomyData full = Parts();
    for (std::size_t number = full.Parts.size(); number < kMostAnatomyParts; ++number)
    {
        AnatomyPart part = full.Parts[1];
        part.Name = "more_" + std::to_string(number);
        part.Bone = "root";
        full.Parts.push_back(part);
    }
    full.Parts.erase(full.Parts.begin() + static_cast<std::ptrdiff_t>(*PartNamed(full, "head")));
    for (AnatomyPart& part : full.Parts)
        if (part.HangsFrom > static_cast<std::int16_t>(*PartNamed(Parts(), "head")))
            --part.HangsFrom;
    Body->Editing.Step(full);
    Show();
    ASSERT_EQ(Parts().Parts.size(), kMostAnatomyParts - 1);
    const std::uint16_t head = PlainBody::IndexOf("head");
    Body->Take({ .What = AnatomyHit::Kind::Flesh, .Index = head });
    ASSERT_EQ(Parts().Parts.size(), kMostAnatomyParts) << "the last one fits";
    const std::string before = Written();
    Body->Take({ .What = AnatomyHit::Kind::Flesh, .Index = PlainBody::IndexOf("finger_l") });
    EXPECT_EQ(Written(), before);
    EXPECT_EQ(TextOf(*BodyCard, "ghosts"), "32 parts is all a body can have.");
}

TEST_F(AnatomyLensTest, ARemovedPartsPickGoesWithItAndEscapeStepsBackToTheWholeBody)
{
    AnatomyLens lens(*Workspace, [](const std::string& skeleton, const std::string&) {
        return SkeletonMesh{ .Path = {}, .Flesh = FleshOf(PlainBody::Mesh(skeleton)) };
    }, &Files);
    EXPECT_EQ(lens.Card().Title, "No body yet");
    AnimationStageMarks marks;
    lens.Tool().Show(View(), marks);
    EXPECT_TRUE(lens.Tool().Click(PixelOf({ -0.1f, 0.3f, 0.0f })));
    const WorkspaceSelectionFacet part = lens.Card();
    EXPECT_EQ(part.Title, "Left shin");
    EXPECT_EQ(part.Subtitle, "man.anatomy.sdata");
    EXPECT_EQ(part.TitleProperty.Key, kAnatomyPartName);
    EXPECT_EQ(lens.Documents().size(), 2u) << "the rig is saved with it, or nothing would name it";
    EXPECT_TRUE(lens.CanDelete());
    EXPECT_TRUE(lens.StepBack());
    EXPECT_FALSE(lens.StepBack());
    EXPECT_FALSE(lens.CanDelete());
    EXPECT_EQ(lens.Card().Title, "2 parts");
}

TEST(AnatomyRegions, WhatBodiesAlreadyUseComesFirstByItsLastWord)
{
    const std::vector<std::string> used{ "Body.Head", "Body.Leg" };
    const std::vector<std::string> tags{ "Anim.Idle", "Body.Arm", "Body.Head", "Other.Head" };
    const std::vector<RegionChoice> choices = RegionChoices(used, tags, "Wing.Leg");
    std::vector<std::string> texts;
    for (const RegionChoice& choice : choices)
        texts.push_back(choice.Text);
    EXPECT_EQ(texts, (std::vector<std::string>{ "Nothing in particular", "Arm", "Head", "Leg", "Wing.Leg", "Anim.Idle",
                                                "Other.Head" }));
}
