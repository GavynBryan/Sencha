// The slots of an entity, added, filled and emptied by hand.

#include "WorkspaceFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "authoring/EditorComponentAdapter.h"
#include "properties/PropertyMoveVerbs.h"
#include "properties/PropertyTree.h"

#include <logic/EntitySlots.h>

#include <string>
#include <string_view>
#include <vector>

namespace
{
class EntitySlotsEditorTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Lever = Scene().CreateEntity(Vec3d::Zero());
        Entities().AddComponent<EntitySlots>(Lever, {});
        SelectEntity(Lever);
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    std::string Placed() { return PersistentEntityIdToString(Scene().PersistentIdOf(Scene().CreateEntity(Vec3d::Zero()))); }

    std::vector<std::string> In(std::string_view slot)
    {
        std::vector<std::string> ids;
        if (const EntitySlot* found = FindEntitySlot(EntitySlotsOf(Entities(), Lever), slot))
            for (const PersistableRef& entity : found->Entities)
                ids.push_back(PersistentEntityIdToString(entity.Target));
        return ids;
    }

    ComponentPropertySource Rows{ Workspace.World, Workspace.Selection, Commands, Workspace.Affordances->Registry() };
    EntityId Lever;
};
} // namespace

TEST_F(EntitySlotsEditorTest, ASlotIsAddedNamedAndRemoved)
{
    ASSERT_EQ(Rows.Act("EntitySlots:slots", "add", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Rows.Act("EntitySlots:slots", "add", {}), PropertyEditResult::Applied);
    ASSERT_EQ(EntitySlotsOf(Entities(), Lever).size(), 2u);
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.slot.name", "bell"), PropertyEditResult::Applied);
    EXPECT_NE(FindEntitySlot(EntitySlotsOf(Entities(), Lever), "bell"), nullptr);
    EXPECT_EQ(Rows.CommitEdit("EntitySlots:slots.bell.name", "Not A Key"), PropertyEditResult::Refused);
    EXPECT_EQ(Rows.CommitEdit("EntitySlots:slots.bell.name", "slot_2"), PropertyEditResult::Refused) << "taken";
    ASSERT_EQ(Rows.Act("EntitySlots:slots.bell", "remove", {}), PropertyEditResult::Applied);
    EXPECT_EQ(EntitySlotsOf(Entities(), Lever).size(), 1u);
    Commands.Undo();
    EXPECT_NE(FindEntitySlot(EntitySlotsOf(Entities(), Lever), "bell"), nullptr);
}

TEST_F(EntitySlotsEditorTest, EntitiesArePutInMovedAndTakenOut)
{
    const std::string first = Placed();
    const std::string second = Placed();
    ASSERT_EQ(Rows.Act("EntitySlots:slots", "add", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.slot.0", first), PropertyEditResult::Applied);
    EXPECT_EQ(Rows.CommitEdit("EntitySlots:slots.slot.1", first), PropertyEditResult::Refused) << "in it already";
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.slot.1", second), PropertyEditResult::Applied);
    ASSERT_EQ(Rows.Act("EntitySlots:slots.slot.1", kMoveEarlierVerb, {}), PropertyEditResult::Applied);
    EXPECT_EQ(In("slot"), (std::vector{ second, first }));
    ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.slot.0", ""), PropertyEditResult::Applied);
    EXPECT_EQ(In("slot"), std::vector{ first });
    Commands.Undo();
    EXPECT_EQ(In("slot"), (std::vector{ second, first }));
}

TEST_F(EntitySlotsEditorTest, AFullSlotTakesNoMore)
{
    ASSERT_EQ(Rows.Act("EntitySlots:slots", "add", {}), PropertyEditResult::Applied);
    for (std::size_t i = 0; i < kEntitySlotMost; ++i)
        ASSERT_EQ(Rows.CommitEdit("EntitySlots:slots.slot." + std::to_string(i), Placed()), PropertyEditResult::Applied);
    const std::string past = "EntitySlots:slots.slot." + std::to_string(kEntitySlotMost);
    const std::vector<PropertyNode> nodes = Rows.Nodes();
    EXPECT_EQ(FindProperty(nodes, past), nullptr);
    EXPECT_EQ(Rows.CommitEdit(past, Placed()), PropertyEditResult::Refused);
}
