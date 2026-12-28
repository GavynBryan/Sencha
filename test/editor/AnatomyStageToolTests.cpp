// A body edited on its character: every drag is one undo and is put back by whatever interrupts it, one side follows
// the other, and the line from a part to what it hangs from is dropped on another without ever making a ring.

#include "AnatomyStudio.h"

#include "EditorTheme.h"

#include <functional>
#include <string>
#include <vector>

namespace
{
struct AnatomyStageToolTest : ::testing::Test, AnatomyStudio
{
    AnatomyStageToolTest() : AnatomyStudio("sencha_anatomy_stage") { KeepAll(); }

    void MakeOval(std::string_view part)
    {
        Pick(part);
        ASSERT_TRUE(Body->Editing.Begin());
        Body->CommitPart(*Body->PickedPart(), [](AnatomyPart& changed) {
            changed.Joint.Swing = ToRadians(50.0f);
            changed.Joint.SwingAcross = ToRadians(25.0f);
        });
        Show();
    }

    struct DraggedKnob
    {
        std::string Part;
        std::string Key;
        float More; // metres or degrees
    };
    // Every kind of knob there is: a capsule's three, a hinge's two and a cone's four.
    static std::vector<DraggedKnob> EveryKnob()
    {
        return { { "shin_l", "shape0:upper_end", 0.05f },   { "shin_l", "shape0:lower_end", 0.05f },
                 { "shin_l", "shape0:radius", 0.03f }, { "shin_l", "joint:max", 25.0f },
                 { "shin_l", "joint:min", -25.0f },    { "upper_arm_l", "joint:lean", 20.0f },
                 { "upper_arm_l", "joint:lean_across", 20.0f },
                 { "upper_arm_l", "joint:max", 25.0f }, { "upper_arm_l", "joint:min", -25.0f } };
    }
};
} // namespace

TEST_F(AnatomyStageToolTest, EveryKnobsDragIsOneUndo)
{
    MakeOval("upper_arm_l");
    for (const DraggedKnob& knob : EveryKnob())
    {
        SCOPED_TRACE(knob.Part + " " + knob.Key);
        Pick(knob.Part);
        Show();
        const std::string before = Written();
        const Vec2d from = *Knob(knob.Key);
        const Vec2d to = *Knob(knob.Key, knob.More);
        Press(from);
        MoveTo((from + to) * 0.5f);
        MoveTo(to);
        EXPECT_NE(Written(), before) << "shown as it moves";
        LetGo(to);
        EXPECT_NE(Written(), before);
        Undo();
        EXPECT_EQ(Written(), before);

        Press(from);
        MoveTo(to);
        EXPECT_NE(Written(), before);
        Router.Route(KeyDownEvent{ .Key = SDLK_ESCAPE, .Modifiers = {} });
        EXPECT_EQ(Written(), before);
        LetGo(to);
    }
}

TEST_F(AnatomyStageToolTest, EachOfAConesWidthKnobsSetsItsOwnWidth)
{
    MakeOval("upper_arm_l");
    const AnatomyJoint before = Part("upper_arm_l").Joint;
    const auto dragged = [&](const char* key) {
        Pick("upper_arm_l");
        Show();
        Drag(*Knob(key), *Knob(key, 20.0f));
        const AnatomyJoint after = Part("upper_arm_l").Joint;
        Undo();
        return after;
    };
    const AnatomyJoint wider = dragged("joint:lean");
    EXPECT_NEAR(ToDegrees(wider.Swing), ToDegrees(before.Swing) + 20.0f, 1.0f);
    EXPECT_EQ(wider.SwingAcross, before.SwingAcross);
    const AnatomyJoint crosswise = dragged("joint:lean_across");
    EXPECT_NEAR(ToDegrees(crosswise.SwingAcross), ToDegrees(before.SwingAcross) + 20.0f, 1.0f);
    EXPECT_EQ(crosswise.Swing, before.Swing);
}

TEST_F(AnatomyStageToolTest, APointedWidthShowsTheLimbWhereItWouldStopBothWaysAndFillsThatFanAlone)
{
    MakeOval("upper_arm_l");
    const auto ghosts = [](const AnimationStageMarks& marks) {
        return std::ranges::count(marks.Strokes, EditorTheme::AnatomyAtLimit, &EditorLineSegment::Color);
    };
    const auto strongestFill = [](const AnimationStageMarks& marks) {
        float strongest = 0.0f;
        for (const ColoredVertex& corner : marks.Fills)
            if (corner.Color.X == EditorTheme::Readout.X && corner.Color.Y == EditorTheme::Readout.Y)
                strongest = std::max(strongest, corner.Color.W);
        return strongest;
    };
    // Of the limb's own colour: the limb, and where it would stop.
    const auto orange = [](const AnimationStageMarks& marks) {
        return std::ranges::count_if(marks.Fills, [](const ColoredVertex& corner) {
            return corner.Color.X == EditorTheme::AnatomyPicked.X && corner.Color.Y == EditorTheme::AnatomyPicked.Y;
        });
    };
    Router.Route(PointerMoveEvent{ .Position = { 1.0f, 1.0f }, .Delta = {}, .Modifiers = {} });
    const AnimationStageMarks quiet = Show();
    EXPECT_EQ(ghosts(quiet), 0);
    for (const char* key : { "joint:lean", "joint:lean_across" })
    {
        SCOPED_TRACE(key);
        MoveTo(*Knob(key));
        const AnimationStageMarks pointed = Show();
        EXPECT_GT(ghosts(pointed), 0);
        EXPECT_GT(strongestFill(pointed), 0.0f);
        EXPECT_EQ(strongestFill(quiet), 0.0f) << "at rest the fans are edges";
        const auto filled = [](const AnimationStageMarks& marks) {
            return std::ranges::count_if(marks.Fills, [](const ColoredVertex& corner) {
                return corner.Color.X == EditorTheme::AnatomyPart.X && corner.Color.Y == EditorTheme::AnatomyPart.Y
                    && corner.Color.W > 0.0f;
            });
        };
        // The picked part is the one filled thing, and pointing at a knob leaves it, where it would stop and that knob.
        EXPECT_EQ(filled(quiet), 0);
        EXPECT_EQ(filled(pointed), 0);
        EXPECT_GT(orange(pointed), 2 * orange(quiet));
        EXPECT_EQ(std::ranges::count(pointed.Strokes, EditorTheme::AnatomyPartEdge, &EditorLineSegment::Color), 0);
        EXPECT_EQ(pointed.Dots.size(), 1u);
        // Whatever lies under a knob is left alone, or it reads as part of what the knob does.
        EXPECT_TRUE(pointed.Labels.size() == 1 && pointed.Labels[0].Text.starts_with("Leans "));
    }
    // And while it is dragged, wherever the pointer has got to.
    Press(*Knob("joint:lean"));
    MoveTo({ 1.0f, 1.0f });
    EXPECT_GT(ghosts(Show()), 0);
    LetGo({ 1.0f, 1.0f });
    MoveTo(*Knob("joint:max"));
    EXPECT_EQ(ghosts(Show()), 0) << "a twist leans it nowhere";
}

TEST_F(AnatomyStageToolTest, APointedBendShowsTheLimbAtBothItsLimits)
{
    Pick("shin_l");
    Show();
    MoveTo(*Knob("joint:max"));
    const AnimationStageMarks marks = Show();
    EXPECT_GT(std::ranges::count(marks.Strokes, EditorTheme::AnatomyAtLimit, &EditorLineSegment::Color), 0);
    EXPECT_EQ(marks.Dots.size(), 1u);
}

TEST_F(AnatomyStageToolTest, ALeanBetweenTheTwoFansIsDrawnAsOneLineInTheWarningColour)
{
    Pick("shin_l");
    ASSERT_TRUE(Body->Editing.Begin());
    Body->CommitPart(*Body->PickedPart(), [](AnatomyPart& shin) {
        shin.Joint = RoundCone(Vec3d::Up(), 0.0f, 0.0f, ToRadians(30.0f));
    });
    const AnimationStageMarks marks = Show();
    EXPECT_GT(std::ranges::count(marks.Strokes, EditorTheme::AnatomyPastLimit, &EditorLineSegment::Color), 1)
        << "the band's end and the line to the worst moment";
}

TEST_F(AnatomyStageToolTest, WithAPartPickedTheOthersStepBackButWhatItHangsFromAndTheOneAcross)
{
    Body->Pick(std::nullopt);
    Show();
    const auto plain = [this] {
        const AnimationStageMarks marks = Show();
        return std::ranges::count(marks.Strokes, EditorTheme::AnatomyPartEdge, &EditorLineSegment::Color);
    };
    const auto all = plain();
    Pick("shin_l");
    Body->Sides = AnatomySides::Both;
    const auto withAcross = plain();
    Body->Sides = AnatomySides::One;
    const auto alone = plain();
    EXPECT_GT(alone, 0) << "what it hangs from";
    EXPECT_GT(withAcross, alone);
    EXPECT_LT(withAcross, all / 2);
}

TEST_F(AnatomyStageToolTest, WhatTheClipsLeanIsInsideTheRimWhereTheConeAllowsItAndRedOutsideIt)
{
    Pick("shin_l");
    ASSERT_TRUE(Body->Editing.Begin());
    Body->CommitPart(*Body->PickedPart(), [](AnatomyPart& shin) {
        shin.Joint = RoundCone(Vec3d::Up(), 0.0f, 0.0f, ToRadians(70.0f));
    });
    const auto pastRim = [&] {
        const AnimationStageMarks marks = Show();
        return std::ranges::count(marks.Strokes, EditorTheme::AnatomyPastLimit, &EditorLineSegment::Color);
    };
    const auto used = [&] {
        const AnimationStageMarks marks = Show();
        return std::ranges::count(marks.Strokes, EditorTheme::AnatomyUsed, &EditorLineSegment::Color);
    };
    EXPECT_EQ(pastRim(), 0) << "they kneel to sixty";
    EXPECT_GT(used(), 0);
    ASSERT_TRUE(Body->Editing.Begin());
    Body->CommitPart(*Body->PickedPart(), [](AnatomyPart& shin) { shin.Joint.Swing = shin.Joint.SwingAcross = ToRadians(30.0f); });
    EXPECT_GT(pastRim(), 0);
    EXPECT_GT(used(), 0) << "and what is inside still is";
}

TEST_F(AnatomyStageToolTest, WhateverInterruptsADragPutsItBackAndLeavesNoUndo)
{
    struct Interruption
    {
        const char* Name;
        std::function<void()> Do;
    };
    const std::vector<Interruption> interruptions{
        { "escape", [this] { Router.Route(KeyDownEvent{ .Key = SDLK_ESCAPE, .Modifiers = {} }); } },
        { "focus lost", [this] { Router.Route(FocusLostEvent{}); } },
        { "another lens", [this] { Tool->Hide(); } },
        { "stepping back", [this] { EXPECT_TRUE(Tool->Cancel()); } },
        { "another edit of the document", [this] { Documents.Sources.CancelEdits(); } },
        { "another part picked", [this] { Body->Pick(std::nullopt); Show(); } },
    };
    for (const Interruption& interruption : interruptions)
    {
        SCOPED_TRACE(interruption.Name);
        Pick("shin_l");
        Show();
        const std::string before = Written();
        const Vec2d from = *Knob("shape0:radius");
        const Vec2d to = *Knob("shape0:radius", 0.04f);
        Press(from);
        MoveTo(to);
        ASSERT_NE(Written(), before);
        interruption.Do();
        EXPECT_EQ(Written(), before);
        LetGo(to);
        EXPECT_EQ(Written(), before) << "nothing is left in hand";
        EXPECT_FALSE(Router.PointerCaptured());
    }
}

TEST_F(AnatomyStageToolTest, ClosingTheDocumentMidDragEndsIt)
{
    Pick("shin_l");
    Show();
    const std::string before = Written();
    const Vec2d to = *Knob("shape0:radius", 0.04f);
    Press(*Knob("shape0:radius"));
    MoveTo(to);
    std::string error;
    ASSERT_NE(Workspace->Documents.OpenOrFocus(kAnatomy, error), nullptr) << error;
    ASSERT_TRUE(Workspace->Documents.Close(Workspace->Documents.ActiveIndex(), DirtyDisposition::Discard, error)) << error;
    Show();
    LetGo(to);
    EXPECT_FALSE(Router.PointerCaptured());
    EXPECT_FALSE(Body->Editing.IsOpen());
    EXPECT_EQ(Written(), before);
}

TEST_F(AnatomyStageToolTest, ADragMovesOnlyWhatIsDraggedAndItsOpposite)
{
    const auto differing = [](const AnatomyData& a, const AnatomyData& b) {
        std::vector<std::string> names;
        for (std::size_t part = 0; part < a.Parts.size(); ++part)
            if (a.Parts[part].Shapes[0].Shape != b.Parts[part].Shapes[0].Shape)
                names.push_back(a.Parts[part].Name);
        std::ranges::sort(names);
        return names;
    };
    for (const AnatomySides sides : { AnatomySides::Both, AnatomySides::One })
    {
        Body->Sides = sides;
        Pick("shin_l");
        Show();
        const AnatomyData before = Parts();
        const Vec2d to = *Knob("shape0:radius", 0.04f);
        Press(*Knob("shape0:radius"));
        MoveTo(to);
        EXPECT_EQ(differing(before, Parts()), (sides == AnatomySides::Both
                                                   ? std::vector<std::string>{ "shin_l", "shin_r" }
                                                   : std::vector<std::string>{ "shin_l" }));
        EXPECT_NEAR(Part("shin_l").Shapes[0].Shape.Radius, before.Parts[*PartNamed(before, "shin_l")].Shapes[0].Shape.Radius + 0.04f,
                    0.004f);
        EXPECT_TRUE(Tool->Cancel());
    }
}

TEST_F(AnatomyStageToolTest, ALinesEndDroppedOnAnotherPartHangsItFromThatAsOneUndo)
{
    ASSERT_EQ(HeldBy("forearm_l"), "upper_arm_l");
    Pick("forearm_l");
    Show();
    const std::string before = Written();
    const Vec2d end = MiddleOf("upper_arm_l");
    Press(end);
    MoveTo(MiddleOf("chest"));
    EXPECT_EQ(Written(), before) << "nothing changes until it is let go";
    LetGo(MiddleOf("chest"));
    Show();
    EXPECT_EQ(HeldBy("forearm_l"), "chest");
    EXPECT_EQ(HeldBy("forearm_r"), "chest");
    Undo();
    EXPECT_EQ(Written(), before);

    for (const auto& interrupt : { std::function<void()>([this] { Router.Route(KeyDownEvent{ .Key = SDLK_ESCAPE, .Modifiers = {} }); }),
                                   std::function<void()>([this] { Router.Route(FocusLostEvent{}); }),
                                   std::function<void()>([this] { Tool->Hide(); }) })
    {
        Show();
        Press(end);
        MoveTo(MiddleOf("chest"));
        interrupt();
        LetGo(MiddleOf("chest"));
        EXPECT_EQ(Written(), before);
        EXPECT_FALSE(Router.PointerCaptured());
    }
}

TEST_F(AnatomyStageToolTest, APartIsNeverHungFromOneThatHangsFromIt)
{
    Pick("thigh_l");
    Show();
    const std::string before = Written();
    Press(MiddleOf("pelvis"));
    MoveTo(MiddleOf("shin_l"));
    const AnimationStageMarks marks = Show();
    EXPECT_TRUE(std::ranges::any_of(marks.Labels, [](const PictureLabel& label) {
        return label.Warns && label.Text == "The left shin hangs from this part";
    }));
    LetGo(MiddleOf("shin_l"));
    EXPECT_EQ(Written(), before);
}

TEST_F(AnatomyStageToolTest, APressThatMeetsNoKnobIsLeftForTurningTheView)
{
    Pick("shin_l");
    Show();
    Press(MiddleOf("head"));
    EXPECT_FALSE(Router.PointerCaptured());
    EXPECT_TRUE(Tool->Click(MiddleOf("head")));
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "head"));
}

TEST_F(AnatomyStageToolTest, ShapesThatAllButCoincideArePickedAndDraggedOneByOne)
{
    AnatomyData body = Parts();
    AnatomyPart& head = body.Parts[*PartNamed(body, "head")];
    head.Shapes.assign(2, { .Shape = CollisionShape::MakeSphere(0.12f), .Region = {} });
    // The second 15 mm further from the eye.
    const Transform3f frame = Body->Posed()->BoneFrame(PlainBody::IndexOf("head"));
    head.Shapes[1].Shape.Center = frame.InverseTransformPoint(frame.Position + View().Forward() * 0.015f);
    Body->Editing.Step(body);
    Show();
    Body->Pick(std::nullopt);

    const Vec2d at = MiddleOf("head");
    for (const std::size_t shape : { 0u, 1u, 0u })
    {
        EXPECT_TRUE(Tool->Click(at));
        ASSERT_EQ(Body->PickedPart(), PartNamed(Parts(), "head"));
        EXPECT_EQ(Body->PickedShape(), shape);
    }
    EXPECT_TRUE(Tool->Click(at));
    Show();
    for (const ValueHandle& handle : HandlesOfPart(*Body->Posed(), Body->Reading(), *Body->PickedPart(), 1, View(), {}))
        EXPECT_FALSE(handle.Key.starts_with("shape0")) << "a knob of one would lie on the other's";
    const std::string before = Written();
    Drag(*Knob("shape1:radius"), *Knob("shape1:radius", 0.05f));
    EXPECT_EQ(Part("head").Shapes[0].Shape.Radius, 0.12f);
    EXPECT_NEAR(Part("head").Shapes[1].Shape.Radius, 0.17f, 0.005f);
    Undo();
    EXPECT_EQ(Written(), before);
}

TEST_F(AnatomyStageToolTest, EveryKnobAndEveryBandSaysWhatItIsWhenPointedAt)
{
    const std::vector<std::pair<DraggedKnob, std::string>> knobs{
        { { "shin_l", "shape0:upper_end", 0.0f }, "Longer or shorter" },
        { { "shin_l", "shape0:radius", 0.0f }, "Thicker or thinner" },
        { { "shin_l", "joint:max", 0.0f }, "Bends this far" },
        { { "shin_l", "joint:min", 0.0f }, "Bends back this far" },
        { { "upper_arm_l", "joint:lean", 0.0f }, "Leans " },
        { { "upper_arm_l", "joint:lean_across", 0.0f }, "Leans " },
        { { "upper_arm_l", "joint:max", 0.0f }, "Twists this far" },
    };
    MakeOval("upper_arm_l");
    for (const auto& [knob, says] : knobs)
    {
        SCOPED_TRACE(knob.Part + " " + knob.Key);
        Pick(knob.Part);
        Show();
        const std::vector<std::string> said = SaidAt(*Knob(knob.Key));
        EXPECT_TRUE(std::ranges::any_of(said, [&](const std::string& text) { return text.starts_with(says); }));
    }

    Pick("shin_l");
    ASSERT_TRUE(Body->Editing.Begin());
    Body->CommitPart(*Body->PickedPart(), [](AnatomyPart& shin) {
        shin.Joint.MinTurn = 0.0f;
        shin.Joint.MaxTurn = ToRadians(20.0f);
    });
    (void)SaidAt({ 1.0f, 1.0f });
    const AnimationStageMarks marks = Show();
    const auto middleOf = [&](const Vec4& colour) {
        std::vector<Vec2d> middles;
        for (const EditorLineSegment& stroke : marks.Strokes)
            if (stroke.Color == colour)
                middles.push_back(PixelOf((stroke.A + stroke.B) * 0.5f));
        EXPECT_FALSE(middles.empty());
        return middles.empty() ? Vec2d{} : middles[middles.size() / 2];
    };
    // Somewhere along it: near an end the knob there speaks instead.
    EXPECT_TRUE(std::ranges::any_of(marks.Strokes, [&](const EditorLineSegment& stroke) {
        return stroke.Color == EditorTheme::AnatomyUsed
            && IsSaidAt(PixelOf((stroke.A + stroke.B) * 0.5f), "Its clips bend it from 0\xC2\xB0 to 60\xC2\xB0");
    }));
    EXPECT_TRUE(IsSaidAt(middleOf(EditorTheme::AnatomyPastLimit), "40\xC2\xB0 past its limit, furthest in kneel"));
    EXPECT_TRUE(IsSaidAt(middleOf(EditorTheme::AnatomyNow), "Where it is now"));
}

TEST_F(AnatomyStageToolTest, NothingIsPointedAtOnceTheCardHasThePointer)
{
    Pick("shin_l");
    const auto saysKnob = [this] {
        const std::vector<PictureLabel> labels = Show().Labels;
        return std::ranges::any_of(labels, [](const PictureLabel& label) { return label.Text.starts_with("Thicker"); });
    };
    (void)SaidAt(*Knob("shape0:radius"));
    ASSERT_TRUE(saysKnob()) << "for as long as no event says otherwise";
    Tool->PointerLeft();
    EXPECT_FALSE(saysKnob());

    for (const auto& [name, says] : { std::pair{ "forearm_l", "left forearm" },
                                      std::pair{ "thigh_l", "Drag onto the part it hangs from" } })
    {
        SCOPED_TRACE(name);
        const Vec2d there = MiddleOf(name);
        ASSERT_TRUE(IsSaidAt(there, says));
        Tool->PointerLeft();
        EXPECT_TRUE(Show().Labels.empty());
        EXPECT_TRUE(IsSaidAt(there, says)) << "and again when it comes back";
    }
}

TEST_F(AnatomyStageToolTest, EveryGhostAClickKeepsIsBrightened)
{
    Undo();
    ASSERT_TRUE(Parts().Parts.empty());
    (void)SaidAt(PixelOf({ -0.1f, 0.3f, 0.0f }));
    const AnimationStageMarks marks = Show();
    const auto bright = std::ranges::count(marks.Strokes, EditorTheme::Hover, &EditorLineSegment::Color);
    Body->Sides = AnatomySides::One;
    (void)Show();
    EXPECT_GT(bright, std::ranges::count(Show().Strokes, EditorTheme::Hover, &EditorLineSegment::Color))
        << "both shins, the thighs and the pelvis, and not one shin alone";
}

TEST_F(AnatomyStageToolTest, SkinOfABoneThatHasAPartSaysAndDoesTheOneThing)
{
    Body->Sides = AnatomySides::One;
    Pick("shin_l");
    const float skin = Part("shin_l").Shapes.front().Shape.Radius;
    ASSERT_TRUE(Body->Editing.Begin());
    Body->CommitPart(*Body->PickedPart(), [](AnatomyPart& shin) { shin.Shapes.front().Shape.Radius = 0.005f; });
    Body->Sides = AnatomySides::Both;
    Body->Pick(std::nullopt);
    Show();
    // Beside the thin shape and on the skin still.
    const Transform3f frame = Body->Posed()->BoneFrame(PlainBody::IndexOf("shin_l"));
    const Vec2d beside = PixelOf(frame.TransformPoint(Part("shin_l").Shapes.front().Shape.Center) + View().Right() * (skin * 0.6f));

    const std::string before = Written();
    EXPECT_TRUE(IsSaidAt(beside, "left shin"));
    EXPECT_FALSE(IsSaidAt(beside, "Click to add a part here and one across from it"));
    EXPECT_TRUE(Tool->Click(beside));
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "shin_l"));
    EXPECT_EQ(Written(), before);

    Body->Sides = AnatomySides::One;
    Pick("shin_r");
    Body->RemovePicked();
    Show();
    EXPECT_TRUE(IsSaidAt(beside, "left shin")) << "with one side worked on, nothing is wanted across";
    Body->Sides = AnatomySides::Both;
    EXPECT_TRUE(IsSaidAt(beside, "Click to add the right shin, across from this one"));
    EXPECT_TRUE(Tool->Click(beside));
    Show();
    EXPECT_TRUE(PartNamed(Parts(), "shin_r"));
    EXPECT_EQ(Body->PickedPart(), PartNamed(Parts(), "shin_l"));
}

TEST_F(AnatomyStageToolTest, AKnobOfTheJointIsDrawnAsOneAndAShapesIsNot)
{
    Pick("shin_l");
    const AnimationStageMarks marks = Show();
    const auto isOfAngle = [&](const char* key) {
        const Vec2d at = *Knob(key);
        const auto dot = std::ranges::find_if(marks.Dots, [&](const PictureDot& drawn) {
            return (drawn.Centre - at).SqrMagnitude() < 0.25f;
        });
        EXPECT_NE(dot, marks.Dots.end()) << key;
        return dot != marks.Dots.end() && dot->OfAngle;
    };
    for (const char* key : { "joint:min", "joint:max" })
        EXPECT_TRUE(isOfAngle(key)) << key;
    for (const char* key : { "shape0:upper_end", "shape0:lower_end", "shape0:radius" })
        EXPECT_FALSE(isOfAngle(key)) << key;
}
