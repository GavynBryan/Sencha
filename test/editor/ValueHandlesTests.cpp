// The handles any editor offers over a value of its own, with no level behind
// them: what begins, previews, keeps and puts back a change.

#include "handles/ValueHandles.h"
#include "viewport/OrbitCamera.h"

#include <SDL3/SDL_keycode.h>
#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <vector>

namespace
{
constexpr ViewportId kView{ 1 };

struct EditedLength
{
    float Kept = 1.0f;
    float Shown = 1.0f;
    int Begun = 0;
    int Commits = 0;
    int Cancels = 0;
    bool Locked = false;
};

class LengthEdit final : public IValueEditTransaction<float>
{
public:
    explicit LengthEdit(EditedLength& length) : Length(length) { ++Length.Begun; }
    void Preview(const float& value) override { Length.Shown = value; }
    void Commit(const float& value) override
    {
        Length.Kept = Length.Shown = value;
        ++Length.Commits;
    }
    void Cancel() override
    {
        Length.Shown = Length.Kept;
        ++Length.Cancels;
    }

private:
    EditedLength& Length;
};

class ValueHandlesTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Router.AddHandler([this](const InputEvent& e, PointerCapture& capture) { return Handles.OnInput(e, capture); });
        Router.AddHandler([this](const InputEvent&, PointerCapture&) {
            ++PassedOn;
            return InputConsumed::No;
        });
    }

    static PixelProjection View()
    {
        OrbitCamera camera;
        camera.Yaw = 0.0f;
        camera.Pitch = 0.0f;
        camera.Distance = 8.0f;
        return PixelProjection(camera.BuildRenderData(1.0f), Rect2d(0.0f, 0.0f, 400.0f, 400.0f));
    }

    std::vector<ValueHandle> Offer()
    {
        std::vector<ValueHandle> handles;
        if (Offered)
            handles.push_back({ .Key = "width",
                                .Label = "Width",
                                .Shape = AxisDistance{ .Origin = {}, .Axis = View().Right(), .Value = Width.Shown },
                                .BeginEdit = [this]() -> std::unique_ptr<IValueEditTransaction<float>> {
                                    return Width.Locked ? nullptr : std::make_unique<LengthEdit>(Width);
                                } });
        handles.push_back({ .Key = "power",
                            .Label = "Power",
                            .Shape = WheeledNumber{ .Centre = {}, .Value = Power.Shown },
                            .BeginEdit = [this] { return std::make_unique<LengthEdit>(Power); } });
        return handles;
    }

    static Vec2d PixelAlong(float metres) { return View().WorldToPixel(View().Right() * metres)->Pixel; }

    InputConsumed Press(float metres)
    {
        return Router.Route(PointerDownEvent{ .Position = PixelAlong(metres), .Button = MouseButton::Left,
                                              .Modifiers = {}, .Viewport = kView });
    }
    InputConsumed Move(float metres)
    {
        return Router.Route(PointerMoveEvent{ .Position = PixelAlong(metres), .Delta = {}, .Modifiers = {}, .Viewport = {} });
    }
    InputConsumed Release(float metres)
    {
        return Router.Route(PointerUpEvent{ .Position = PixelAlong(metres), .Button = MouseButton::Left, .Modifiers = {},
                                            .Viewport = kView });
    }
    InputConsumed Wheel() { return Router.Route(WheelEvent{ .Position = {}, .Delta = 1.0f, .Modifiers = {} }); }

    bool Offered = true;
    int PassedOn = 0;
    EditedLength Width;
    EditedLength Power;
    ValueHandles Handles{ [] { return std::vector<HandleView>{ { .Id = kView, .Projection = View() } }; },
                          [this] { return Offer(); } };
    InputRouter Router;
};
} // namespace

TEST_F(ValueHandlesTest, ADragPreviewsEachMoveAndIsKeptOnceWhenLetGo)
{
    EXPECT_EQ(Press(1.0f), InputConsumed::Yes);
    EXPECT_TRUE(Router.PointerCaptured());
    (void)Move(1.5f);
    EXPECT_NEAR(Width.Shown, 1.5f, 0.02f);
    (void)Move(2.0f);
    EXPECT_FLOAT_EQ(Width.Kept, 1.0f);
    EXPECT_EQ(Release(2.0f), InputConsumed::Yes);
    EXPECT_NEAR(Width.Kept, 2.0f, 0.02f);
    EXPECT_EQ(Width.Commits, 1);
    EXPECT_EQ(Width.Cancels, 0);
    EXPECT_FALSE(Router.PointerCaptured());
    EXPECT_FALSE(Handles.IsChanging());
}

TEST_F(ValueHandlesTest, AClickThatNeverMovedKeepsNothing)
{
    (void)Press(1.0f);
    (void)Release(1.0f);
    EXPECT_EQ(Width.Commits, 0);
    EXPECT_EQ(Width.Cancels, 1);
}

TEST_F(ValueHandlesTest, APressOnNoKnobOrOnALockedOneIsLeftToOthers)
{
    EXPECT_EQ(Press(3.0f), InputConsumed::No);
    Width.Locked = true;
    EXPECT_EQ(Press(1.0f), InputConsumed::No);
    EXPECT_EQ(PassedOn, 2);
    EXPECT_FALSE(Handles.IsChanging());
}

TEST_F(ValueHandlesTest, AnUnfinishedDragIsPutBackByEscapeByLostFocusAndByTheHandleGoing)
{
    const std::function<void()> interruptions[] = {
        [this] { EXPECT_EQ(Router.Route(KeyDownEvent{ .Key = SDLK_ESCAPE, .Modifiers = {} }), InputConsumed::Yes); },
        [this] { (void)Router.Route(FocusLostEvent{}); },
        [this] { Handles.Cancel(); },
        [this] {
            Offered = false;
            (void)Handles.Publish();
            Offered = true;
        },
    };
    int cancels = 0;
    for (const std::function<void()>& interrupt : interruptions)
    {
        (void)Press(1.0f);
        (void)Move(2.0f);
        interrupt();
        EXPECT_FLOAT_EQ(Width.Shown, 1.0f);
        EXPECT_EQ(Width.Cancels, ++cancels);
        EXPECT_FALSE(Router.PointerCaptured());
        (void)Release(2.0f);
        EXPECT_EQ(Width.Commits, 0);
    }
}

TEST_F(ValueHandlesTest, AChangeOutlivedByItsHandlesIsPutBack)
{
    auto handles = std::make_unique<ValueHandles>(
        [] { return std::vector<HandleView>{ { .Id = kView, .Projection = View() } }; }, [this] { return Offer(); });
    InputRouter router;
    router.AddHandler([&](const InputEvent& e, PointerCapture& capture) { return handles->OnInput(e, capture); });
    (void)router.Route(PointerDownEvent{ .Position = PixelAlong(1.0f), .Button = MouseButton::Left, .Modifiers = {},
                                         .Viewport = kView });
    (void)router.Route(PointerMoveEvent{ .Position = PixelAlong(2.0f), .Delta = {}, .Modifiers = {},
                                         .Viewport = kView });
    handles.reset();
    EXPECT_FLOAT_EQ(Width.Shown, 1.0f);
}

TEST_F(ValueHandlesTest, AWheelOverANumberIsOneStepOnceItRests)
{
    (void)Move(0.0f);
    EXPECT_EQ(Wheel(), InputConsumed::Yes);
    EXPECT_EQ(Wheel(), InputConsumed::Yes);
    EXPECT_NEAR(Power.Shown, 1.21f, 1e-4f) << "a tenth more each turn";
    EXPECT_EQ(Power.Begun, 1);
    EXPECT_EQ(Power.Commits, 0);
    for (int frame = 0; frame < 30; ++frame)
        (void)Handles.Publish();
    EXPECT_EQ(Power.Commits, 1);

    (void)Move(1.0f);
    EXPECT_EQ(Wheel(), InputConsumed::No) << "over another value's knob";
    (void)Move(2.5f);
    EXPECT_EQ(Wheel(), InputConsumed::No) << "far from it";
}

TEST_F(ValueHandlesTest, OnlyTheKnobUnderThePointerIsHotAndSaysItsValue)
{
    (void)Move(3.0f);
    std::vector<HandleMarks> marks = Handles.Publish();
    ASSERT_EQ(marks.size(), 1u);
    ASSERT_EQ(marks[0].Knobs.size(), 1u) << "a number the wheel changes has none";
    EXPECT_FALSE(marks[0].Knobs[0].Hot);
    EXPECT_TRUE(marks[0].Readouts.empty());

    (void)Move(1.0f);
    marks = Handles.Publish();
    EXPECT_TRUE(marks[0].Knobs[0].Hot);
    ASSERT_EQ(marks[0].Readouts.size(), 1u);
    EXPECT_EQ(marks[0].Readouts[0].Text, "Width  1.00");
}
