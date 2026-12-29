#include <sencha/testing/UiLayoutTest.h>
#include <sencha/testing/UiPointerEvents.h>

#include <SDL3/SDL_events.h>

#include <string>
#include <vector>

// A field marked `autofocus` takes the keyboard when it comes into view, so what brought it can be typed into at once.
namespace
{
constexpr auto kTyping = UiModelPropertyId{ 1 };
constexpr auto kText = UiModelPropertyId{ 2 };
constexpr auto kFields = UiModelRowsId{ 1 };

constexpr std::string_view kStyle = "input { display: block; width: 100px; height: 20px; }";

class UiFieldFocusTest : public UiLayoutTest
{
protected:
    void OpenFields(std::string_view body)
    {
        UiScreenDesc desc;
        desc.ModelName = "fields";
        desc.Properties = { UiModelProperty{ "typing", UiValue(std::string{}), false },
                            UiModelProperty{ "text", UiValue(std::string("1.25")), true } };
        desc.RowLists = { "rows" };
        ASSERT_TRUE(OpenMarkup(body, kStyle, RenderExtent{ 400, 300 }, desc).IsValid());
        Settle();
    }

    void Settle()
    {
        for (int frame = 0; frame < 3; ++frame)
            Refresh();
    }

    void Show(std::string_view field)
    {
        ASSERT_TRUE(Ui().SetValue(Screen(), kTyping, UiValue(std::string(field))));
        Settle();
    }

    void Type(const char* text)
    {
        SDL_Event event{};
        event.type = SDL_EVENT_TEXT_INPUT;
        event.text.text = text;
        (void)Ui().ProcessPlatformEvent(event);
        Settle();
    }

    [[nodiscard]] std::string Text() { return std::string(Ui().GetValue(Screen(), kText).AsString()); }
};
} // namespace

TEST_F(UiFieldFocusTest, AFieldThatAppearsIsTypedIntoAtOnceInPlaceOfWhatItHeld)
{
    OpenFields(R"(<input type="text" autofocus="" data-if="typing == 'one'" data-value="text"/>)");
    ASSERT_FALSE(Ui().Capture().Keyboard) << "a field nobody can see has the keyboard";

    Show("one");
    EXPECT_TRUE(Ui().Capture().Keyboard);
    Type("7");
    EXPECT_EQ(Text(), "7");

    Show("");
    EXPECT_FALSE(Ui().Capture().Keyboard) << "the field went and kept the keyboard";
}

TEST_F(UiFieldFocusTest, AFieldInsideWhatAppearsDoesToo)
{
    OpenFields(R"(<div data-if="typing == 'one'"><input type="text" autofocus="" data-value="text"/></div>)");
    Show("one");
    Type("7");
    EXPECT_EQ(Text(), "7");
    Show("");
    EXPECT_FALSE(Ui().Capture().Keyboard) << "what held the field went, and the field kept the keyboard";
    Show("one");
    Type("8");
    EXPECT_EQ(Text(), "8") << "it took the keyboard only the first time";
}

TEST_F(UiFieldFocusTest, AFieldThatDoesNotAskIsLeftAlone)
{
    OpenFields(R"(<input type="text" data-if="typing == 'one'" data-value="text"/>)");
    Show("one");
    EXPECT_FALSE(Ui().Capture().Keyboard);
}

TEST_F(UiFieldFocusTest, AFieldLeftWhileItShowsDoesNotTakeTheKeyboardBack)
{
    OpenFields(R"(<input type="text" autofocus="" data-if="typing == 'one'" data-value="text"/>)");
    Show("one");
    ASSERT_TRUE(Ui().Capture().Keyboard);
    UiClickAt(Ui(), 300.0f, 200.0f);
    Settle();
    EXPECT_FALSE(Ui().Capture().Keyboard);
}

TEST_F(UiFieldFocusTest, TheNextFieldTakesItFromTheOneBefore)
{
    // A list whose rows each hold a field, one of them shown: the numbers of a vector.
    OpenFields(R"(<div data-for="row : rows">)"
               R"(<input type="text" autofocus="" data-if="typing == row.key" data-value="row.value"/></div>)");
    std::vector<UiRow> rows{ UiRow{ "X", "1", "", true }, UiRow{ "Y", "2", "", true } };
    rows[0].Key = "x";
    rows[1].Key = "y";
    ASSERT_TRUE(Ui().SetRows(Screen(), kFields, rows));
    Show("x");
    Type("7");
    Show("y");
    Type("8");
    const std::vector<UiRow> typed = Ui().GetRows(Screen(), kFields);
    ASSERT_EQ(typed.size(), 2u);
    EXPECT_EQ(typed[0].Value, "7");
    EXPECT_EQ(typed[1].Value, "8");
}

TEST_F(UiFieldFocusTest, AFieldTakesTextOnItsOwnWindowWhicheverWasLastUsed)
{
    constexpr std::uint32_t kOtherWindow = 42;
    OpenFields(R"(<input type="text" autofocus="" data-if="typing == 'one'" data-value="text"/>)");
    Ui().SetSurfaceWindow(Surface(), kOtherWindow);
    const UiSurfaceId main = Ui().CreateSurface("main", RenderExtent{ 400, 300 });
    UiClickAt(Ui(), 300.0f, 200.0f);

    Show("one");
    EXPECT_TRUE(Ui().Capture(kOtherWindow).Keyboard);
    EXPECT_FALSE(Ui().Capture(0).Keyboard) << "it took text on the window that was last clicked";
    Ui().DestroySurface(main);
}
