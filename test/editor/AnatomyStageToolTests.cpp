// A body edited on its character: every drag is one undo and is put back by whatever interrupts it, one side follows
// the other, and the line from a part to what it hangs from is dropped on another without ever making a ring.

#include "AnatomyStudio.h"

#include <functional>
#include <string>
#include <vector>

namespace
{
struct AnatomyStageToolTest : ::testing::Test, AnatomyStudio
{
    AnatomyStageToolTest() : AnatomyStudio("sencha_anatomy_stage") { KeepAll(); }

    struct DraggedKnob
    {
        std::string Part;
        std::string Key;
        float More; // metres or degrees
    };
    // Every kind of knob there is: a capsule's three, a hinge's two and a cone's three.
    static std::vector<DraggedKnob> EveryKnob()
    {
        return { { "shin_l", "shape0:upper_end", 0.05f },   { "shin_l", "shape0:lower_end", 0.05f },
                 { "shin_l", "shape0:radius", 0.03f }, { "shin_l", "joint:max", 25.0f },
                 { "shin_l", "joint:min", -25.0f },    { "upper_arm_l", "joint:lean", 20.0f },
                 { "upper_arm_l", "joint:max", 25.0f }, { "upper_arm_l", "joint:min", -25.0f } };
    }
};
} // namespace

TEST_F(AnatomyStageToolTest, EveryKnobsDragIsOneUndo)
{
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
    }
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
    for (const ValueHandle& handle : HandlesOfPart(*Body->Posed(), Body->Reading(), *Body->PickedPart(), 1, {}))
        EXPECT_FALSE(handle.Key.starts_with("shape0")) << "a knob of one would lie on the other's";
    const std::string before = Written();
    Drag(*Knob("shape1:radius"), *Knob("shape1:radius", 0.05f));
    EXPECT_EQ(Part("head").Shapes[0].Shape.Radius, 0.12f);
    EXPECT_NEAR(Part("head").Shapes[1].Shape.Radius, 0.17f, 0.005f);
    Undo();
    EXPECT_EQ(Written(), before);
}
