#include "ui/ScreenModel.h"

#include <gtest/gtest.h>

TEST(ScreenModel, OnlyWhatIsDeclaredEditableTakesWhatAFieldWrites)
{
    ScreenModel model("asset://screen.rml", "screen");
    const UiModelPropertyId shown = model.Property("shown", UiValue(std::string("a")));
    const UiModelPropertyId typed = model.EditableProperty("typed", UiValue(std::string("b")));

    const std::vector<UiModelProperty>& properties = model.Description().Properties;
    ASSERT_EQ(properties.size(), 2u);
    EXPECT_EQ(shown, UiPropertyIdAt(0));
    EXPECT_EQ(typed, UiPropertyIdAt(1));
    EXPECT_FALSE(properties[0].Editable);
    EXPECT_TRUE(properties[1].Editable);
    EXPECT_EQ(properties[1].Path, "typed");
    EXPECT_EQ(properties[1].Initial.AsString(), "b");
}
