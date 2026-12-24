// A type finds its own id however many types there are and wherever they fall.

#include <ecs/ComponentIdTable.h>

#include <gtest/gtest.h>

TEST(ComponentIdTable, ATypeNeverInsertedHasNoId)
{
    ComponentIdTable table;
    EXPECT_EQ(table.Find(ComponentTypeId{ 7 }), InvalidComponentId);
    table.Insert(ComponentTypeId{ 7 }, 0);
    EXPECT_EQ(table.Find(ComponentTypeId{ 7 }), 0);
    EXPECT_EQ(table.Find(ComponentTypeId{ 7 + (1ull << 32) }), InvalidComponentId) << "it would take the same slot";
}

TEST(ComponentIdTable, AFullTableOfTypesThatShareASlotKeepsEachApart)
{
    ComponentIdTable table;
    const auto type = [](std::size_t index) { return ComponentTypeId{ (index << 32) | 0x1FF }; };
    for (std::size_t index = 0; index < MaxComponents; ++index)
        table.Insert(type(index), static_cast<ComponentId>(index));
    for (std::size_t index = 0; index < MaxComponents; ++index)
        ASSERT_EQ(table.Find(type(index)), index);
    EXPECT_EQ(table.Find(type(MaxComponents)), InvalidComponentId);
}
