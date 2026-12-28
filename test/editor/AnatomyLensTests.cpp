// A rig given its first anatomy, and that anatomy worked on from its card: files made and put away by one undo, parts
// changed by hand left alone, a variant that stays a patch, and the most a body can hold.

#include "AnatomyStudio.h"

#include "authoring/AnatomyMirror.h"

#include "authoring/AnatomyCharacter.h"

#include "authoring/AnatomyLens.h"
#include "authoring/AnatomyProblems.h"
#include "authoring/AnatomyRegions.h"
#include "authoring/AnimationRigDocumentEdits.h"
#include "presenters/PropertySheet.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <utility>
#include <vector>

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
    // His rig with these clips in place of the one it has, and the body begun on it.
    void OpenRigPlaying(std::vector<std::string> clips)
    {
        std::string error;
        ASSERT_TRUE(Workspace->CreateRig({ .Name = "mover", .Clips = std::move(clips), .Preset = AnimationRigPreset::Prop,
                                           .UpperBodyJoint = {} }, error)) << error;
        Show();
    }
    [[nodiscard]] std::string PartsAt(std::size_t fineness) const
    {
        return std::to_string(Body->Character().Fits[fineness].Parts.size());
    }
};
} // namespace

TEST_F(AnatomyLensTest, TheFirstGhostKeptMakesTheAnatomyBesideItsRigAndOneUndoTakesBothAway)
{
    ASSERT_EQ(NamedInRig(), "");
    ASSERT_FALSE(IsMade());
    EXPECT_EQ(On->Whole.Title(), "No body yet");
    ASSERT_FALSE(Body->Reading().Ghosts.empty());

    EXPECT_TRUE(Tool->Click(PixelOf({ -0.1f, 0.3f, 0.0f })));
    EXPECT_EQ(Body->Editing.Error(), "");
    EXPECT_EQ(NamedInRig(), kAnatomy);
    EXPECT_TRUE(IsMade());
    ASSERT_EQ(Parts().Parts.size(), 5u) << "the one across from it, their thighs and the pelvis they join at";
    EXPECT_EQ(LoaderRefuses(), "");
    EXPECT_EQ(TextOf(On->File, "file"), "man.anatomy.sdata, which man.rig.sdata now uses. Save writes both.");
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
    EXPECT_EQ(Parts().Parts.size(), 5u);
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
    EXPECT_EQ(TextOf(On->Whole, "ghosts"), "Every part is kept. Click one to change it.");
}

TEST_F(AnatomyLensTest, ABareLimbClickedIsAPartOfItsOwn)
{
    ASSERT_EQ(Set(On->Whole, "fineness", PartsAt(0)), PropertyEditResult::Applied);
    KeepAll();
    ASSERT_FALSE(PartNamed(Parts(), "finger_l"));
    Body->Take({ .What = AnatomyHit::Kind::Flesh, .Index = PlainBody::IndexOf("finger_l") });
    EXPECT_TRUE(PartNamed(Parts(), "finger_l"));
    EXPECT_TRUE(PartNamed(Parts(), "finger_r"));
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "finger_l"));
    EXPECT_EQ(LoaderRefuses(), "");
}

TEST_F(AnatomyLensTest, TheSliderIsOneUndoAndLeavesAPartChangedByHand)
{
    KeepAll();
    Pick("shin_l");
    Show();
    Drag(*Knob("shape0:radius"), *Knob("shape0:radius", 0.03f));
    const CollisionShape shaped = Part("shin_l").Shapes[0].Shape;
    ASSERT_FALSE(Body->Reading().AsGuessed[*PartNamed(Parts(), "shin_l")]);
    EXPECT_EQ(VerbOf(On->Part, "edited"), "Both Back to the Guess");

    const std::string before = Written();
    ASSERT_TRUE(On->Whole.BeginEdit("fineness"));
    for (const std::size_t step : { 0u, 1u, 3u, 4u })
    {
        const bool already = TextOf(On->Whole, "fineness") == PartsAt(step);
        ASSERT_EQ(On->Whole.PreviewEdit("fineness", PartsAt(step)),
                  already ? PropertyEditResult::Unchanged : PropertyEditResult::Applied) << step;
        EXPECT_EQ(TextOf(On->Whole, "fineness"), PartsAt(step)) << "the slider says how many parts there will be";
        EXPECT_EQ(Part("shin_l").Shapes[0].Shape, shaped) << step;
        EXPECT_EQ(Part("shin_r").Shapes.size(), 1u) << step;
    }
    On->Whole.CancelEdit("fineness");
    EXPECT_EQ(Written(), before);
    EXPECT_EQ(Body->Subject.Fineness(), kUsualFineness);

    ASSERT_EQ(Set(On->Whole, "fineness", PartsAt(0)), PropertyEditResult::Applied);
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
    ASSERT_NE(VerbOf(On->Part, "edited"), "");
    EXPECT_EQ(On->Part.Act("edited", "guess", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_EQ(VerbOf(On->Part, "edited"), "");
}

TEST_F(AnatomyLensTest, ACardsChangesReachBothSidesAndAreOneUndoEach)
{
    KeepAll();
    Pick("shin_l");
    const auto undoes = [&](IPropertySource& card, std::string_view key, std::string_view value) {
        const std::string before = Written();
        EXPECT_EQ(Set(card, key, value), PropertyEditResult::Applied) << key;
        const std::string after = Written();
        EXPECT_NE(after, before) << key;
        Undo();
        EXPECT_EQ(Written(), before) << key;
        Documents.Sources.Redo();
        Show();
        EXPECT_EQ(Written(), after) << key;
        Pick(PartNamed(Parts(), "calf_l") ? "calf_l" : "shin_l");
    };
    undoes(On->Part, "name", "Left calf");
    EXPECT_TRUE(PartNamed(Parts(), "calf_l"));
    EXPECT_TRUE(PartNamed(Parts(), "calf_r"));
    EXPECT_EQ(HeldBy("foot_l"), "calf_l") << "what hung from it follows its name";
    undoes(On->Joint, "bends", "Cone");
    EXPECT_EQ(Part("calf_r").Joint.Kind, AnatomyJointKind::Cone);
    undoes(On->Shape, "shape.radius", "0.09");
    EXPECT_FLOAT_EQ(Part("calf_r").Shapes[0].Shape.Radius, 0.09f);
    undoes(On->Joint, "turn.lean", "35");
    EXPECT_NEAR(ToDegrees(Part("calf_r").Joint.Swing), 35.0f, 0.1f);
    undoes(On->Joint, "turn.lean_across", "20");
    EXPECT_NEAR(ToDegrees(Part("calf_r").Joint.SwingAcross), 20.0f, 0.1f);
    undoes(On->Joint, "turn.oval", "-30");
    EXPECT_NEAR(ToDegrees(OvalTurnOf(Part("calf_l").Joint)), -30.0f, 0.1f);
    undoes(On->Joint, "holder", "pelvis");
    EXPECT_EQ(HeldBy("calf_r"), "pelvis");
    EXPECT_EQ(Set(On->Joint, "holder", "left foot"), PropertyEditResult::Refused);
    EXPECT_EQ(Set(On->Part, "name", "thigh"), PropertyEditResult::Refused) << "there is a left thigh";
}

TEST_F(AnatomyLensTest, AShapeIsSplitAndRemovedOnBothSidesAsOneUndoEach)
{
    KeepAll();
    Pick("shin_l");
    const std::string whole = Written();
    const CollisionShape one = Part("shin_l").Shapes[0].Shape;
    EXPECT_EQ(On->Shape.Act("remove", "remove", {}), PropertyEditResult::Gone) << "a part has one at the least";
    ASSERT_EQ(On->Shape.Act("split", "split", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Part("shin_l").Shapes.size(), 2u);
    ASSERT_EQ(Part("shin_r").Shapes.size(), 2u);
    for (const AnatomyShape& half : Part("shin_l").Shapes)
        EXPECT_LT(half.Shape.HalfHeight, one.HalfHeight);
    EXPECT_GT((Part("shin_l").Shapes[0].Shape.Center - Part("shin_l").Shapes[1].Shape.Center).Magnitude(), 0.1f)
        << "each on its own half of the limb";
    EXPECT_FALSE(Body->Reading().AsGuessed[*Body->PickedPart()]);

    EXPECT_EQ(Set(On->Hits, "region", "A plain hit"), PropertyEditResult::Applied);
    const std::string split = Written();
    ASSERT_EQ(On->Shape.Act("remove", "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Part("shin_l").Shapes.size(), 1u);
    EXPECT_EQ(Part("shin_r").Shapes.size(), 1u);
    Undo();
    EXPECT_EQ(Written(), split);
    while (Written() != whole && Documents.Sources.CanUndo())
        Undo();
    EXPECT_EQ(Written(), whole);
}

TEST_F(AnatomyLensTest, ABodyHoldsNoMoreThanTheMostShapesAndSaysShapes)
{
    KeepAll();
    Pick("head");
    Body->RemovePicked();
    Pick("chest");
    Body->Editing.Step(ChangePart(Body->Character(), Parts(), *Body->PickedPart(), [&](AnatomyPart& chest) {
        while (chest.Shapes.size() + Parts().Parts.size() < kMostBodyParts)
            chest.Shapes.push_back(AnatomyShape(chest.Shapes.front()));
    }, AnatomySides::One));
    ASSERT_EQ(ShapeCount(Parts()), kMostBodyParts - 1);
    Pick("shin_l");
    EXPECT_EQ(TextOf(On->Shape, "split"), "There is room for 1 more shape, and this takes 2.");
    EXPECT_EQ(VerbOf(On->Shape, "split"), "");
    (void)On->Shape.Act("split", "split", {});
    EXPECT_EQ(ShapeCount(Parts()), kMostBodyParts - 1) << "both shins would have to be split";
    Pick("chest");
    EXPECT_EQ(VerbOf(On->Shape, "split"), "Split in Two");
    EXPECT_EQ(On->Shape.Act("split", "split", {}), PropertyEditResult::Applied);
    EXPECT_EQ(ShapeCount(Parts()), kMostBodyParts);

    constexpr const char* kFull = "A body has at most 64 shapes, and this one has them all.";
    EXPECT_EQ(TextOf(On->Shape, "split"), kFull);
    ASSERT_EQ(Body->Reading().Ghosts.size(), 1u) << "the head";
    EXPECT_EQ(TextOf(On->Whole, "ghosts"), std::string("1 is still a ghost. ") + kFull);
    EXPECT_EQ(VerbOf(On->Whole, "ghosts"), "");
    const Vec2d head = PixelOf(Body->Posed()->BoneFrame(PlainBody::IndexOf("head")).TransformPoint({ 0.0f, 0.12f, 0.0f }));
    EXPECT_TRUE(IsSaidAt(head, kFull)) << "and not Keep the head";
    const std::string before = Written();
    EXPECT_TRUE(Tool->Click(head));
    EXPECT_EQ(Written(), before);
}

TEST_F(AnatomyLensTest, TheWeightIsTheWholeBodys)
{
    KeepAll();
    EXPECT_EQ(Set(On->Whole, "weight", "92.5"), PropertyEditResult::Applied);
    EXPECT_FLOAT_EQ(Parts().Mass, 92.5f);
    EXPECT_EQ(Set(On->Whole, "weight", "light"), PropertyEditResult::Refused);
    EXPECT_EQ(Set(On->Whole, "weight", "-1"), PropertyEditResult::Applied);
    EXPECT_GT(Parts().Mass, 0.0f);
}

TEST_F(AnatomyLensTest, AProblemIsSaidOnItsPartAndOnBothCards)
{
    KeepAll();
    Pick("shin_l");
    ASSERT_EQ(Set(On->Joint, "turn.max", "20"), PropertyEditResult::Applied);
    ASSERT_EQ(Set(On->Joint, "turn.min", "-20"), PropertyEditResult::Applied);
    ASSERT_EQ(Body->Reading().Problems.size(), 1u) << "no clip bends the right one";
    const std::string said = "Bends 40\xC2\xB0 past its limit, furthest in kneel";
    EXPECT_EQ(TextOf(On->Part, "problem"), said + ".");
    const auto warnings = [&](Vec2d pointer) {
        std::vector<std::string> texts;
        (void)SaidAt(pointer);
        for (const PictureLabel& label : Show().Labels)
            if (label.Warns)
                texts.push_back(label.Text);
        return texts;
    };
    const Vec2d away{ 1.0f, 1.0f };
    EXPECT_EQ(warnings(away), (std::vector<std::string>{ said }));
    Body->Pick(std::nullopt);
    EXPECT_EQ(warnings(away), (std::vector<std::string>{ "!" })) << "a mark, and no words over the body";
    EXPECT_EQ(warnings(MiddleOf("shin_l")),
              (std::vector<std::string>{ "The left shin bends 40\xC2\xB0 past its limit, furthest in kneel." }));
    EXPECT_EQ(TextOf(On->Problems, "problem.0"), said) << "it is the one side only";
    const std::vector<PropertyNode> problems = On->Problems.Nodes();
    ASSERT_EQ(problems.size(), 1u);
    EXPECT_EQ(problems.front().Descriptor.Label, "Left shin");
    EXPECT_EQ(On->Problems.Act("problem.0", "show", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "shin_l"));
}

TEST_F(AnatomyLensTest, ALimbAndTheOneAcrossFromItAreOneProblemToldByTheWorse)
{
    AddClip("asset://hop.sanim", PlainBody::Bending("shin_r", Vec3d::Right(), ToRadians(75.0f)));
    OpenRigPlaying({ "asset://kneel.sanim", "asset://hop.sanim" });
    KeepAll();
    Pick("shin_l");
    ASSERT_EQ(Set(On->Joint, "turn.max", "20"), PropertyEditResult::Applied);
    EXPECT_EQ(Listed(), (std::vector<std::pair<std::string, std::string>>{
                            { "Left and right shin",
                              "The right shin bends 55\xC2\xB0 past its limit, furthest in hop." } }));
    EXPECT_EQ(On->Problems.Act("problem.0", "show", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "shin_r"));
}

TEST_F(AnatomyLensTest, ShowingAProblemTakesTheStageToWhereItIsWorstAndChangesNothing)
{
    AddClip("asset://rest.sanim", PlainBody::Bending("head", Vec3d::Right(), 0.0f));
    KeepAll();
    Pick("shin_l");
    ASSERT_EQ(Set(On->Joint, "turn.max", "20"), PropertyEditResult::Applied);
    const std::string before = Written();
    const auto isAtTheWorst = [&] {
        const AnimationAuditionSelection& on = Workspace->Audition;
        return on.ClipPath == "asset://kneel.sanim" && !on.Session.IsPlaying()
            && std::abs(on.Session.NormalizedTime() - 1.0) < 0.001
            && Workspace->Viewport.Source == AnimationViewportSource::Audition;
    };
    const auto elsewhere = [&] {
        ASSERT_TRUE(Workspace->AuditionClip("asset://rest.sanim"));
        Workspace->Viewport.Source = AnimationViewportSource::Simulation;
        ASSERT_FALSE(isAtTheWorst());
    };
    elsewhere();
    Body->Pick(std::nullopt);
    EXPECT_EQ(On->Problems.Act("problem.0", "show", {}), PropertyEditResult::Applied);
    EXPECT_TRUE(isAtTheWorst());
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "shin_l"));

    elsewhere();
    EXPECT_EQ(VerbOf(On->Part, "problem"), "Show");
    EXPECT_EQ(On->Part.Act("problem", "show", {}), PropertyEditResult::Applied);
    EXPECT_TRUE(isAtTheWorst());
    EXPECT_EQ(Written(), before);
    Workspace->ExtractViewport();
    Show();
    EXPECT_NEAR(ToDegrees(PlaceJoint(*Body->Posed(), Body->Reading(), *Body->PickedPart())->Turn), 60.0f, 0.5f)
        << "and he stands bent as far as he goes";
}

TEST_F(AnatomyLensTest, WhatAButtonDoesToBothSidesIsOnTheButton)
{
    KeepAll();
    AnatomyLens lens(*Workspace, [](const std::string& skeleton, const std::string&) {
        return SkeletonMesh{ .Path = {}, .Flesh = FleshOf(PlainBody::Mesh(skeleton)) };
    }, &Files);
    (void)lens.Card();
    const auto labelOfDelete = [&](const char* name) {
        AnimationStageMarks marks;
        lens.Tool().Show(View(), marks);
        EXPECT_TRUE(lens.Tool().Click(MiddleOf(name)));
        return lens.Card().LabelOf({ .Id = "edit.delete", .Label = "Delete" });
    };
    EXPECT_EQ(labelOfDelete("shin_l"), "Delete Both");
    EXPECT_EQ(labelOfDelete("head"), "Delete") << "there is one head";

    Pick("shin_l");
    ASSERT_EQ(Set(On->Shape, "shape.radius", "0.09"), PropertyEditResult::Applied);
    EXPECT_EQ(VerbOf(On->Part, "edited"), "Both Back to the Guess");
    Body->Sides = AnatomySides::One;
    EXPECT_EQ(VerbOf(On->Part, "edited"), "Back to the Guess");
}

TEST_F(AnatomyLensTest, AFootTheSkeletonHangsElsewhereIsNoMatterForTheWholeBodysCard)
{
    ASSERT_FALSE(Body->Reading().Ghosts.empty());
    for (const PropertyNode& node : On->Whole.Nodes())
        EXPECT_EQ(node.Value.find("elsewhere"), std::string::npos) << node.Value;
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
    EXPECT_EQ(Set(On->Joint, "bends", "Cone"), PropertyEditResult::Applied);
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
    for (const char* name : { "head", "foot_l" })
    {
        Pick(name);
        Body->RemovePicked();
    }
    AnatomyData full = Parts();
    while (full.Parts.size() < kMostAnatomyParts - 1)
    {
        full.Parts.push_back({ .Name = "more_" + std::to_string(full.Parts.size()), .Bone = "root", .HangsFrom = 0,
                               .Joint = {}, .Shapes = { { .Shape = CollisionShape::MakeSphere(0.002f), .Region = {} } } });
    }
    Body->Editing.Step(full);
    Show();
    ASSERT_EQ(Parts().Parts.size(), kMostAnatomyParts - 1);
    ASSERT_EQ(Body->Reading().Ghosts.size(), 3u);
    const Vec2d foot = PixelOf({ -0.1f, 0.06f, 0.05f });
    const Vec2d head = PixelOf({ 0.0f, 1.7f, 0.0f });
    std::string before = Written();
    EXPECT_TRUE(IsSaidAt(foot, "There is room for 1 more part, and this takes 2.")) << "the feet";
    EXPECT_TRUE(Tool->Click(foot));
    EXPECT_EQ(Written(), before) << "neither one of the two";
    EXPECT_EQ(TextOf(On->Whole, "ghosts"), "3 are still ghosts. There is room for 1 more part, and this takes 3.");
    EXPECT_EQ(VerbOf(On->Whole, "ghosts"), "");
    EXPECT_EQ(On->Whole.Act("ghosts", "keep", {}), PropertyEditResult::Refused);
    EXPECT_EQ(Written(), before);

    EXPECT_TRUE(IsSaidAt(head, "Keep the head"));
    EXPECT_TRUE(Tool->Click(head));
    Show();
    ASSERT_EQ(Parts().Parts.size(), kMostAnatomyParts) << "the last one fits";
    before = Written();
    constexpr const char* kFull = "A body has at most 32 parts, and this one has them all.";
    EXPECT_TRUE(IsSaidAt(foot, kFull));
    EXPECT_TRUE(Tool->Click(foot));
    EXPECT_EQ(Written(), before);
    EXPECT_EQ(TextOf(On->Whole, "ghosts"), std::string("2 are still ghosts. ") + kFull);
}

TEST_F(AnatomyLensTest, EveryKeepLeavesABodyTheGameLoads)
{
    const auto kept = [&](std::vector<const char*> bones, AnatomySides sides) {
        SCOPED_TRACE(bones.front());
        Body->Sides = sides;
        std::vector<std::uint16_t> joints;
        for (const char* bone : bones)
            joints.push_back(PlainBody::IndexOf(bone));
        ASSERT_TRUE(Body->Keep(Body->Keeping(joints))) << Body->Editing.Error();
        Show();
        EXPECT_EQ(LoaderRefuses(), "");
        EXPECT_EQ(LooseParts(Parts()).size(), 1u);
        for (const char* bone : bones)
            EXPECT_TRUE(PartNamed(Parts(), bone)) << bone;
        Undo();
        EXPECT_TRUE(Parts().Parts.empty()) << "one undo";
    };
    kept({ "shin_l" }, AnatomySides::One);
    kept({ "shin_l" }, AnatomySides::Both);
    kept({ "shin_l", "head" }, AnatomySides::One);
    kept({ "forearm_l", "forearm_r" }, AnatomySides::One);
}

TEST_F(AnatomyLensTest, WhatAKeepBringsWithItIsSaidBeforeTheClickAndIsWhatItBrings)
{
    const Vec2d shin = PixelOf({ -0.1f, 0.3f, 0.0f });
    EXPECT_TRUE(IsSaidAt(shin, "Keep the left and right shin, and what joins them"));
    Body->Sides = AnatomySides::One;
    EXPECT_TRUE(IsSaidAt(shin, "Keep the left shin"));
    Body->Sides = AnatomySides::Both;
    EXPECT_TRUE(Tool->Click(shin));
    Show();
    EXPECT_EQ(Parts().Parts.size(), 5u);
    EXPECT_TRUE(IsSaidAt(PixelOf({ 0.0f, 1.7f, 0.0f }), "Keep the head")) << "it hangs from the pelvis as it is";
}

TEST_F(AnatomyLensTest, APartRemovedFromTheMiddleLeavesABodyTheGameLoads)
{
    KeepAll();
    Pick("shin_l");
    Body->RemovePicked();
    Show();
    EXPECT_EQ(HeldBy("foot_l"), "thigh_l");
    EXPECT_EQ(LoaderRefuses(), "");
    EXPECT_TRUE(On->Problems.Nodes().empty());
}

TEST_F(AnatomyLensTest, ABodyInPiecesIsSaidToGoUnusedAndIsJoinedByWhatIsMissing)
{
    KeepAll();
    Pick("pelvis");
    Body->RemovePicked();
    Show();
    EXPECT_NE(LoaderRefuses(), "");
    EXPECT_EQ(TextOf(On->Problems, "loose"),
              "The game uses none of this body until the left and right thigh are joined to the rest.");
    EXPECT_EQ(VerbOf(On->Problems, "join"), "Keep the pelvis") << "and not one thigh from the other";
    EXPECT_EQ(On->Problems.Act("join", "join", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_EQ(LoaderRefuses(), "");
    EXPECT_EQ(HeldBy("thigh_l"), "pelvis");
    EXPECT_EQ(HeldBy("thigh_r"), "pelvis");
    EXPECT_EQ(HeldBy("chest"), "pelvis");
    EXPECT_TRUE(On->Problems.Nodes().empty());
}

TEST_F(AnatomyLensTest, ARigWithAnErrorInItStillNamesTheBodyMadeForIt)
{
    std::string error;
    DataDocument* rig = Workspace->Documents.OpenOrFocus(kRig, error);
    ASSERT_NE(rig, nullptr) << error;
    JsonValue broken = rig->CopyRoot();
    broken.Find("data")->AsObject().emplace_back("sockets", JsonValue("none"));
    Workspace->Documents.ApplyEdit(*rig, std::move(broken), DataEdit::Step);
    ASSERT_FALSE(rig->ValidationErrors().empty());

    EXPECT_TRUE(Tool->Click(PixelOf({ -0.1f, 0.3f, 0.0f })));
    Show();
    ASSERT_NE(Body->Subject.Document(), nullptr);
    EXPECT_EQ(Body->Subject.Document()->VirtualPath(), kAnatomy);
    EXPECT_EQ(NamedInRig(), "") << "as the last version of it without an error has it";
    EXPECT_TRUE(Tool->Click(PixelOf({ 0.0f, 1.7f, 0.0f })));
    Show();
    EXPECT_TRUE(PartNamed(Parts(), "head"));
    EXPECT_TRUE(PartNamed(Parts(), "shin_l"));
    EXPECT_FALSE(std::filesystem::exists(Project.Root / "animation/man/man.anatomy_2.sdata"));
}

TEST_F(AnatomyLensTest, AllowingWhatTheClipsUseWidensBothSidesAsOneUndo)
{
    KeepAll();
    Pick("shin_l");
    ASSERT_EQ(Set(On->Joint, "turn.max", "20"), PropertyEditResult::Applied);
    const std::string before = Written();
    ASSERT_EQ(VerbOf(On->Part, "widen"), "Allow 20\xC2\xB0 \xE2\x86\x92 60\xC2\xB0");
    EXPECT_EQ(On->Part.Act("widen", "widen", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_NEAR(ToDegrees(Part("shin_l").Joint.MaxTurn), 60.0f, 0.1f);
    EXPECT_NEAR(ToDegrees(Part("shin_r").Joint.MaxTurn), 60.0f, 0.1f);
    EXPECT_TRUE(Body->Reading().Problems.empty());
    EXPECT_EQ(TextOf(On->Part, "problem"), "");
    EXPECT_EQ(VerbOf(On->Part, "widen"), "");
    Undo();
    EXPECT_EQ(Written(), before);
}

TEST_F(AnatomyLensTest, WideningTakesWhatEitherSideUsesAndNarrowsNeither)
{
    AddClip("asset://hop.sanim", PlainBody::Bending("shin_r", Vec3d::Right(), ToRadians(75.0f)));
    OpenRigPlaying({ "asset://kneel.sanim", "asset://hop.sanim" });
    KeepAll();
    const auto limitTo = [&](const char* name, const char* most) {
        Pick(name);
        ASSERT_EQ(Set(On->Joint, "turn.max", most), PropertyEditResult::Applied);
    };
    limitTo("shin_l", "20");
    EXPECT_EQ(VerbOf(On->Part, "widen"), "Allow 20\xC2\xB0 \xE2\x86\x92 75\xC2\xB0") << "the right one bends further";
    ASSERT_EQ(On->Part.Act("widen", "widen", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_NEAR(ToDegrees(Part("shin_l").Joint.MaxTurn), 75.0f, 0.1f);
    EXPECT_NEAR(ToDegrees(Part("shin_r").Joint.MaxTurn), 75.0f, 0.1f);
    EXPECT_TRUE(Body->Reading().Problems.empty());

    Body->Sides = AnatomySides::One;
    limitTo("shin_l", "20");
    limitTo("shin_r", "120");
    Body->Sides = AnatomySides::Both;
    Pick("shin_l");
    ASSERT_EQ(On->Part.Act("widen", "widen", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_NEAR(ToDegrees(Part("shin_l").Joint.MaxTurn), 120.0f, 0.1f);
    EXPECT_NEAR(ToDegrees(Part("shin_r").Joint.MaxTurn), 120.0f, 0.1f) << "it had more room, and keeps it";
}

TEST_F(AnatomyLensTest, ConesThatTurnAboutOneAxisAreWidenedToOneWhateverTheirOvals)
{
    const Vec3d crosswise = Vec3d::Forward();
    AddClip("asset://left.sanim", PlainBody::Bending("thigh_l", crosswise, ToRadians(40.0f)));
    AddClip("asset://right.sanim", PlainBody::Bending("thigh_r", Vec3d::Right(), ToRadians(70.0f)));
    OpenRigPlaying({ "asset://left.sanim", "asset://right.sanim" });
    KeepAll();
    const Transform3f left = Body->Character().Bound[PlainBody::IndexOf("thigh_l")];
    const Transform3f right = Body->Character().Bound[PlainBody::IndexOf("thigh_r")];
    const auto set = [&](const char* name, const AnatomyJoint& joint) {
        Pick(name);
        Body->Sides = AnatomySides::One;
        ASSERT_TRUE(Body->Editing.Begin());
        Body->CommitPart(*Body->PickedPart(), [&](AnatomyPart& part) { part.Joint = joint; });
        Body->Sides = AnatomySides::Both;
        Show();
    };
    AnatomyJoint oval = Part("thigh_l").Joint;
    oval = RoundCone(oval.Kind == AnatomyJointKind::Cone ? oval.Axis : LiesAlong(Part("thigh_l")), 0.0f, 0.0f,
                     ToRadians(30.0f));
    oval.SwingAcross = ToRadians(15.0f);

    // Ten degrees apart, then one of them round, with either picked.
    struct Case
    {
        bool Round;
        const char* Picked;
    };
    for (const auto& [round, picked] : { Case{ false, "thigh_l" }, Case{ true, "thigh_l" }, Case{ true, "thigh_r" } })
    {
        SCOPED_TRACE(testing::Message() << round << " " << picked);
        AnatomyJoint other = MirroredJoint(oval, left, right);
        SetOvalTurn(other, OvalTurnOf(other) + ToRadians(10.0f));
        if (round)
            other.SwingAcross = other.Swing;
        set("thigh_l", oval);
        set("thigh_r", other);
        Pick(picked);
        Show();
        ASSERT_EQ(On->Part.Act("widen", "widen", {}), PropertyEditResult::Applied);
        Show();
        EXPECT_TRUE(TurnsAlike(MirroredJoint(Part("thigh_r").Joint, right, left), Part("thigh_l").Joint));
        EXPECT_EQ(Part("thigh_r").Joint.Swing, Part("thigh_l").Joint.Swing);
        EXPECT_EQ(Part("thigh_r").Joint.SwingAcross, Part("thigh_l").Joint.SwingAcross);
        EXPECT_NE(Part("thigh_l").Joint.Swing, Part("thigh_l").Joint.SwingAcross) << "still an oval";
        EXPECT_TRUE(Body->Reading().Problems.empty()) << "each side's clips are allowed";
    }

    // About another axis there is no width of the one that is a width of the other.
    AnatomyJoint apart = MirroredJoint(oval, left, right);
    apart.Axis = Quatf::FromAxisAngle(apart.Toward, ToRadians(20.0f)).RotateVector(apart.Axis);
    set("thigh_l", oval);
    set("thigh_r", apart);
    Pick("thigh_l");
    Show();
    ASSERT_EQ(On->Part.Act("widen", "widen", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_NE(Part("thigh_r").Joint.Swing, Part("thigh_l").Joint.Swing);
    EXPECT_FALSE(TurnsAlike(MirroredJoint(Part("thigh_r").Joint, right, left), Part("thigh_l").Joint));
}

TEST_F(AnatomyLensTest, AChangeMirroredPastTheMostShapesIsRefusedWholeAndSaid)
{
    KeepAll();
    const auto shapesOf = [&](const char* name, std::size_t count) {
        Pick(name);
        ASSERT_TRUE(Body->Editing.Step(ChangePart(Body->Character(), Parts(), *Body->PickedPart(), [&](AnatomyPart& part) {
            part.Shapes.resize(count, AnatomyShape(part.Shapes.front()));
        }, AnatomySides::One)));
    };
    shapesOf("shin_l", 5);
    shapesOf("chest", kMostBodyParts - ShapeCount(Parts()));
    ASSERT_EQ(ShapeCount(Parts()), kMostBodyParts - 1) << "the chest's own is one of them";
    Pick("shin_l");
    EXPECT_EQ(TextOf(On->Shape, "split"), "There is room for 1 more shape, and this takes 6.");
    EXPECT_EQ(On->Shape.Act("split", "split", {}), PropertyEditResult::Refused);

    const std::string before = Written();
    const std::string why = "There is room for 1 more shape, and this takes 4.";
    EXPECT_EQ(Set(On->Shape, "shape.radius", "0.09"), PropertyEditResult::Refused);
    EXPECT_EQ(Written(), before);
    EXPECT_EQ(TextOf(On->Part, "error"), why);
    Show();
    Press(*Knob("shape0:radius"));
    MoveTo(*Knob("shape0:radius", 0.03f));
    EXPECT_EQ(Written(), before) << "nor is it shown as if it were done";
    EXPECT_EQ(TextOf(On->Part, "error"), why) << "as it is dragged";
    LetGo(*Knob("shape0:radius", 0.03f));
    EXPECT_EQ(Written(), before);
    EXPECT_FALSE(Body->Subject.Document()->IsEditing());
    EXPECT_EQ(LoaderRefuses(), "");

    Body->Sides = AnatomySides::One;
    EXPECT_EQ(Set(On->Shape, "shape.radius", "0.09"), PropertyEditResult::Applied) << "by itself it takes nothing";
    EXPECT_EQ(TextOf(On->Part, "error"), "");
}

TEST_F(AnatomyLensTest, AHingeDraggedOrTypedShutStopsAtTheLeastTheGameTakes)
{
    KeepAll();
    Pick("shin_l");
    ASSERT_EQ(Part("shin_l").Joint.Kind, AnatomyJointKind::Hinge);
    ASSERT_EQ(Set(On->Joint, "turn.min", "0"), PropertyEditResult::Applied);
    ASSERT_EQ(Set(On->Joint, "turn.max", "0"), PropertyEditResult::Applied);
    EXPECT_EQ(LoaderRefuses(), "");
    EXPECT_NEAR(ToDegrees(Part("shin_l").Joint.MaxTurn), 1.0f, 0.05f);
    EXPECT_NEAR(ToDegrees(Part("shin_r").Joint.MaxTurn), 1.0f, 0.05f);

    ASSERT_EQ(Set(On->Joint, "turn.max", "40"), PropertyEditResult::Applied);
    Drag(*Knob("joint:max"), *Knob("joint:max", -60.0f));
    EXPECT_EQ(LoaderRefuses(), "");
    EXPECT_NEAR(ToDegrees(Part("shin_l").Joint.MaxTurn), 1.0f, 0.05f);
}

TEST_F(AnatomyLensTest, AnEditLetGoOfAfterAnotherRigIsOpenedEndsOnTheBodyItBeganOn)
{
    KeepAll();
    Pick("shin_l");
    Show();
    const std::string before = Written();
    const auto endsAfterAnotherRig = [&](const char* rig, const std::function<void()>& begin,
                                         const std::function<void()>& end) {
        SCOPED_TRACE(rig);
        begin();
        ASSERT_NE(JsonFormat(Workspace->Documents.Find(kAnatomy)->Root()), before);
        std::string error;
        ASSERT_TRUE(Workspace->CreateRig({ .Name = rig, .Clips = { "asset://kneel.sanim" },
                                           .Preset = AnimationRigPreset::Prop, .UpperBodyJoint = {} }, error)) << error;
        Body->Subject.Refresh();
        end();
        const DataDocument* anatomy = Workspace->Documents.Find(kAnatomy);
        ASSERT_NE(anatomy, nullptr);
        EXPECT_FALSE(anatomy->IsEditing());
        EXPECT_EQ(JsonFormat(anatomy->Root()), before);
        ASSERT_TRUE(Workspace->OpenRig(kRig, DirtyDisposition::Discard));
        Body->Subject.Refresh();
        Pick("shin_l");
    };
    endsAfterAnotherRig("released", [&] {
        ASSERT_TRUE(Body->Editing.Begin());
        Body->PreviewPart(*Body->PickedPart(), [](AnatomyPart& shin) { shin.Shapes[0].Shape.Radius = 0.1f; });
    }, [&] { Body->CommitPart(0, [](AnatomyPart&) {}); });
    endsAfterAnotherRig("typed", [&] {
        ASSERT_TRUE(On->Shape.BeginEdit("shape.radius"));
        ASSERT_EQ(On->Shape.PreviewEdit("shape.radius", "0.1"), PropertyEditResult::Applied);
    }, [&] { (void)On->Shape.CommitEdit("shape.radius", "0.1"); });
    endsAfterAnotherRig("slid", [&] {
        ASSERT_TRUE(On->Whole.BeginEdit("fineness"));
        ASSERT_EQ(On->Whole.PreviewEdit("fineness", PartsAt(0)), PropertyEditResult::Applied);
    }, [&] { (void)On->Whole.CommitEdit("fineness", PartsAt(0)); });
}

TEST_F(AnatomyLensTest, ALoosePartIsListedOnce)
{
    KeepAll();
    Pick("pelvis");
    Body->RemovePicked();
    Show();
    const auto naming = std::ranges::count_if(Listed(), [](const auto& row) {
        return (row.first + row.second).find("thigh") != std::string::npos;
    });
    EXPECT_EQ(naming, 1);
    Pick("thigh_l");
    EXPECT_EQ(TextOf(On->Part, "problem"), "Hangs from nothing.") << "its own card still says so";
}

TEST_F(AnatomyLensTest, AFaultWrittenByHandIsSaidOnBothCardsAndPutRightFromThePartsOwn)
{
    KeepAll();
    const std::string sound = Written();
    const auto saysAndMends = [&](const char* name, const std::string& says, const std::string& act,
                                  const std::function<void(JsonValue& part)>& broken) {
        SCOPED_TRACE(says);
        WriteByHand([&](JsonValue& data) { broken(WrittenPart(data, name)); });
        ASSERT_NE(LoaderRefuses(), "");
        EXPECT_NE(TextOf(On->Problems, "faults"), "") << "that the game uses none of it";
        Pick(name);
        EXPECT_TRUE(TextOf(On->Part, "problem").starts_with(says)) << TextOf(On->Part, "problem");
        EXPECT_EQ(VerbOf(On->Part, "problem"), act);
        EXPECT_EQ(On->Part.Act("problem", "mend", {}), PropertyEditResult::Applied);
        Show();
        EXPECT_EQ(LoaderRefuses(), "");
        EXPECT_EQ(TextOf(On->Problems, "faults"), "");
        while (Written() != sound)
            Undo();
    };
    saysAndMends("shin_l", "Has a joint that cannot be made.", "Guess Its Joint", [](JsonValue& shin) {
        *shin.Find("joint") = *JsonParse(R"({ "type": "hinge", "axis": [1, 0, 0], "min": 0, "max": 0 })");
    });
    saysAndMends("shin_l", "Names no axis", "Guess Its Joint", [](JsonValue& shin) {
        *shin.Find("joint") = *JsonParse(R"({ "type": "cone", "swing": 20 })");
    });
    saysAndMends("pelvis", "Hangs from nothing, so it has no joint.", "Guess Its Joint", [](JsonValue& pelvis) {
        pelvis.AsObject().emplace_back("joint", *JsonParse(R"({ "type": "cone", "axis": [0, 1, 0], "swing": 20 })"));
    });
    saysAndMends("thigh_l", "Hangs from itself", "Hang It as Guessed", [](JsonValue& thigh) {
        *thigh.Find("hangs_from") = "foot_l";
    });
    saysAndMends("pelvis", "Hangs from itself", "Hang It as Guessed", [](JsonValue& pelvis) {
        pelvis.AsObject().emplace_back("hangs_from", "chest");
    });
}

// The game names one fault of a part at a time, so putting one right may bring up the next.
TEST_F(AnatomyLensTest, APartWithTwoFaultsIsPutRightOneAfterTheOther)
{
    KeepAll();
    WriteByHand([&](JsonValue& data) {
        *WrittenPart(data, "thigh_l").Find("hangs_from") = "foot_l";
        *WrittenPart(data, "shin_l").Find("joint") = *JsonParse(R"({ "type": "hinge", "axis": [1, 0, 0] })");
    });
    Pick("shin_l");
    ASSERT_EQ(VerbOf(On->Part, "problem"), "Guess Its Joint");
    EXPECT_EQ(On->Part.Act("problem", "mend", {}), PropertyEditResult::Applied) << Body->Editing.Error();
    Pick("thigh_l");
    ASSERT_EQ(VerbOf(On->Part, "problem"), "Hang It as Guessed");
    EXPECT_EQ(On->Part.Act("problem", "mend", {}), PropertyEditResult::Applied) << Body->Editing.Error();
    Show();
    EXPECT_EQ(LoaderRefuses(), "");
}

TEST_F(AnatomyLensTest, AJointPutRightLeavesTheOtherSideAlone)
{
    KeepAll();
    Body->Sides = AnatomySides::One;
    Pick("shin_r");
    ASSERT_EQ(On->Shape.Act("split", "split", {}), PropertyEditResult::Applied);
    Body->Sides = AnatomySides::Both;
    WriteByHand([&](JsonValue& data) {
        *WrittenPart(data, "shin_l").Find("joint") = *JsonParse(R"({ "type": "hinge", "axis": [1, 0, 0] })");
    });
    Pick("shin_l");
    EXPECT_EQ(On->Part.Act("problem", "mend", {}), PropertyEditResult::Applied) << Body->Editing.Error();
    EXPECT_EQ(LoaderRefuses(), "");
    EXPECT_EQ(Part("shin_r").Shapes.size(), 2u);
}

TEST_F(AnatomyLensTest, EverythingWrongWithTheWholeBodyIsInOneRow)
{
    KeepAll();
    WriteByHand([&](JsonValue& data) {
        *data.Find("mass") = 0.0;
        data.Find("parts")->AsArray().clear();
    });
    const std::vector<PropertyNode> nodes = On->Problems.Nodes();
    EXPECT_EQ(std::ranges::count(nodes, "refused", &PropertyNode::Key), 1);
    const std::string said = TextOf(On->Problems, "refused");
    EXPECT_NE(said.find("weight"), std::string::npos) << said;
    EXPECT_NE(said.find("at least one part"), std::string::npos) << said;
}

TEST_F(AnatomyLensTest, WhatOnlyTheFileKnowsIsSaidInTheLoadersWords)
{
    KeepAll();
    WriteByHand([&](JsonValue& data) { *WrittenPart(data, "foot_l").Find("hangs_from") = "boot_l"; });
    ASSERT_NE(LoaderRefuses(), "");
    const std::string listed = TextOf(On->Problems, "loose") + TextOf(On->Problems, "refused");
    EXPECT_NE(listed.find("The game uses none of this body"), std::string::npos) << listed;
    WriteByHand([&](JsonValue& data) { data.Find("parts")->AsArray().clear(); });
    ASSERT_NE(LoaderRefuses(), "");
    EXPECT_EQ(TextOf(On->Problems, "refused"), "The game uses none of this body. An anatomy has at least one part.");
}

TEST_F(AnatomyLensTest, AnotherRigOpenedMidDragPutsBackTheBodyTheDragBeganOn)
{
    KeepAll();
    Pick("shin_l");
    Show();
    const std::string before = Written();
    Press(*Knob("shape0:radius"));
    MoveTo(*Knob("shape0:radius", 0.03f));
    ASSERT_NE(Written(), before);
    std::string error;
    ASSERT_TRUE(Workspace->CreateRig({ .Name = "other", .Clips = { "asset://kneel.sanim" },
                                       .Preset = AnimationRigPreset::Prop, .UpperBodyJoint = {} }, error)) << error;
    Show();
    const DataDocument* anatomy = Workspace->Documents.Find(kAnatomy);
    ASSERT_NE(anatomy, nullptr);
    EXPECT_FALSE(anatomy->IsEditing());
    EXPECT_EQ(JsonFormat(anatomy->Root()), before);
}

TEST_F(AnatomyLensTest, APartsShapesArePickedOneAfterTheOtherFromItsCard)
{
    KeepAll();
    Pick("shin_l");
    EXPECT_EQ(TextOf(On->Shape, "shape"), "") << "there is only the one";
    EXPECT_EQ(TextOf(On->Shape, "split"), "") << "one shape follows a straight shin well";
    ASSERT_EQ(On->Shape.Act("split", "split", {}), PropertyEditResult::Applied);
    Show();
    EXPECT_EQ(TextOf(On->Shape, "shape"), "1 of 2");
    for (const auto& [verb, now] : { std::pair{ kNextVerb, "2 of 2" }, std::pair{ kNextVerb, "1 of 2" },
                                     std::pair{ kPreviousVerb, "2 of 2" }, std::pair{ kPreviousVerb, "1 of 2" } })
    {
        EXPECT_EQ(On->Shape.Act("shape", verb, {}), PropertyEditResult::Applied);
        EXPECT_EQ(TextOf(On->Shape, "shape"), now);
    }
}

TEST_F(AnatomyLensTest, ThePartEverythingHangsFromSaysWhyItHasNoBend)
{
    KeepAll();
    Pick("pelvis");
    EXPECT_EQ(TextOf(On->Joint, "root"), "It has no joint: everything else hangs from this part.");
    Pick("foot_l");
    EXPECT_EQ(TextOf(On->Joint, "holder"), "left shin");
    EXPECT_EQ(TextOf(On->Joint, "disagrees"),
              "Its bone hangs elsewhere on the skeleton. That is fine: the left foot goes by this.");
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
    ASSERT_EQ(part.Sections.size(), 5u) << "the part, its shape, its joint, its hits, and the file just made";
    ASSERT_NE(part.Sections.front().Source, nullptr);
    EXPECT_NE(TextOf(*part.Sections.front().Source, "file"), "");
    EXPECT_EQ(part.TitleProperty.Key, kAnatomyPartName);
    EXPECT_EQ(lens.Documents().size(), 2u) << "the rig is saved with it, or nothing would name it";
    EXPECT_TRUE(lens.CanDelete());
    EXPECT_TRUE(lens.StepBack());
    EXPECT_FALSE(lens.StepBack());
    EXPECT_FALSE(lens.CanDelete());
    EXPECT_EQ(lens.Card().Title, "Body of 5 parts");
}

TEST(AnatomyRegions, WhatBodiesAlreadyUseComesFirstByItsLastWord)
{
    const std::vector<std::string> used{ "Body.Head", "Body.Leg" };
    const std::vector<std::string> tags{ "Anim.Idle", "Body.Arm", "Body.Head", "Other.Head" };
    const std::vector<RegionChoice> choices = RegionChoices(used, tags, "Wing.Leg");
    std::vector<std::string> texts;
    for (const RegionChoice& choice : choices)
        texts.push_back(choice.Text);
    EXPECT_EQ(texts, (std::vector<std::string>{ "A plain hit", "Arm", "Head", "Leg", "Wing.Leg", "Anim.Idle",
                                                "Other.Head" }));
}
