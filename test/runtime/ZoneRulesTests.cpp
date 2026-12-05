#include <zone/ZoneRules.h>

#include <gtest/gtest.h>

#include <optional>

namespace
{
    std::optional<int> Engine(int) { return 1; }
    std::optional<int> Game(int) { return 2; }
    std::optional<int> Silent(int) { return std::nullopt; }
}

TEST(ZoneRules, AGamesRuleIsAskedBeforeTheEnginesWhicheverIsRegisteredFirst)
{
    ZoneRuleTable<std::optional<int> (*)(int)> table;
    table.Register(&Engine, ZoneRuleOwner::Engine);
    EXPECT_EQ(table.FirstAnswer(0), 1);
    table.Register(&Game);
    EXPECT_EQ(table.FirstAnswer(0), 2);
    ASSERT_EQ(table.Ordered().size(), 2u);
    EXPECT_EQ(table.Ordered()[0], &Game);
}

TEST(ZoneRules, ARuleWithNoAnswerLeavesItToTheNextAndARepeatChangesNothing)
{
    ZoneRuleTable<std::optional<int> (*)(int)> table;
    table.Register(&Engine, ZoneRuleOwner::Engine);
    table.Register(&Silent);
    table.Register(&Silent);
    EXPECT_EQ(table.Ordered().size(), 2u);
    EXPECT_EQ(table.FirstAnswer(0), 1);
    EXPECT_EQ(ZoneRuleTable<std::optional<int> (*)(int)>{}.FirstAnswer(0), std::nullopt);
}
