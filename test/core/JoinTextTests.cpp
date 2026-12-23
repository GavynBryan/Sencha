#include <core/text/JoinText.h>

#include <gtest/gtest.h>

#include <vector>

TEST(JoinText, PutsTheSeparatorOnlyBetweenParts)
{
    EXPECT_EQ(JoinText({}, ", "), "");
    EXPECT_EQ(JoinText(std::vector<std::string>{ "one" }, ", "), "one");
    EXPECT_EQ(JoinText(std::vector<std::string>{ "one", "", "three" }, "; "), "one; ; three");
}
