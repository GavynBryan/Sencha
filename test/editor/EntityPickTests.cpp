// Setting a reference by clicking its target in a view: a tool on loan for one click, which the
// inspector asks for and which gives back whatever tool it interrupted.

#include "ReferenceProbe.h"
#include "ViewGestureFixture.h"

#include "authoring/ComponentPropertySource.h"
#include "authoring/EditorComponentAdapter.h"
#include "document/EntityNameComponent.h"
#include "overlay/EditorOverlayState.h"
#include "properties/PropertyTree.h"
#include "tools/ToolContext.h"

#include <algorithm>
#include <optional>
#include <string>

namespace
{
constexpr std::string_view kTarget = "ReferenceProbe/target";
const Vec3d kNowhere{ 9.0f, 0.0f, 9.0f };

class EntityPickTest : public ViewGestureTest
{
protected:
    static void SetUpTestSuite()
    {
        ViewGestureTest::SetUpTestSuite();
        RegisterReferenceProbe();
    }

    void SetUp() override
    {
        ViewGestureTest::SetUp();
        Lever = Named("Lever", { -3.0f, 0.0f, 0.0f });
        Gate = Named("Gate", { 0.0f, 0.0f, 0.0f });
        Lamp = Named("Lamp", { 3.0f, 0.0f, 0.0f });
        Entities().AddComponent<ReferenceProbe>(Lever, {});
        SelectEntity(Lever);
        Rows.PointWith([this](EntityPick pick) { return Workspace.Interaction.PickEntity(std::move(pick)); });
    }

    ::World& Entities() { return Scene().GetRegistry().Components; }
    ToolRegistry& Tools() { return *Workspace.Interaction.Tools; }
    std::string_view InHand() { return Tools().GetActiveTool()->GetId(); }
    std::string Hint() { return Tools().GetActiveTool()->Hint(*Workspace.Interaction.Context); }
    PersistentEntityId Target() { return std::as_const(Entities()).TryGet<ReferenceProbe>(Lever)->Target.Target; }

    EntityId Named(const std::string& name, const Vec3d& at)
    {
        const EntityId entity = AddBrush(at);
        Entities().TryGet<EntityNameComponent>(entity)->Value = InlineString<64>(name);
        return entity;
    }

    void Ask() { ASSERT_EQ(Rows.Act(kTarget, EntityReferenceVerbs::Point, {}), PropertyEditResult::Applied); }

    void Click(const Vec3d& at)
    {
        Move(at);
        Press(at);
        Release(at);
    }

    ComponentPropertySource Rows{ Workspace.World, Workspace.Selection, Commands, Workspace.Affordances->Registry() };
    EntityId Lever;
    EntityId Gate;
    EntityId Lamp;
};
} // namespace

TEST_F(EntityPickTest, AClickSetsTheReferenceAndGivesBackTheToolItInterrupted)
{
    ASSERT_TRUE(Tools().Activate("brush"));
    Ask();
    EXPECT_EQ(InHand(), "entity_pick");
    EXPECT_NE(Hint().find("Target"), std::string::npos) << "it says which field it is for: " << Hint();
    EXPECT_FALSE(Target().IsValid());

    Click({ 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(Target(), Scene().PersistentIdOf(Gate));
    EXPECT_EQ(InHand(), "brush");
    EXPECT_EQ(Workspace.Selection.GetPrimarySelection().Entity, Lever) << "what is being edited stays selected";
    Commands.Undo();
    EXPECT_FALSE(Target().IsValid()) << "one step, undone whole";
}

TEST_F(EntityPickTest, TheEntityThatWouldBeTakenIsShownUnderThePointer)
{
    Ask();
    Move(Vec3d{ 3.0f, 0.0f, 0.0f });
    EXPECT_EQ(Workspace.Interaction.Overlay.Hover.Element.Entity, Lamp);
    Move(kNowhere);
    EXPECT_FALSE(Workspace.Interaction.Overlay.Hover.Element.IsValid());
}

TEST_F(EntityPickTest, OneThatWillNotDoIsRefusedByNameAndTheNextClickStillCounts)
{
    std::optional<EntityId> taken;
    ASSERT_TRUE(Workspace.Interaction.PickEntity({ .For = "Door",
                                                   .Admits = [this](EntityId entity) { return entity == Gate; },
                                                   .Take = [&](EntityId entity) { taken = entity; } }));
    Click({ 3.0f, 0.0f, 0.0f });
    EXPECT_FALSE(taken.has_value());
    EXPECT_NE(Hint().find("Lamp"), std::string::npos) << Hint();
    Click(kNowhere);
    EXPECT_EQ(InHand(), "entity_pick") << "a click on nothing is not an answer";
    Click({ 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(taken, Gate);
}

TEST_F(EntityPickTest, APartOfWhatIsWantedStandsForIt)
{
    ASSERT_TRUE(Scene().SetParent(Lamp, Gate));
    Scene().RefreshDerivedTransforms();
    std::optional<EntityId> taken;
    ASSERT_TRUE(Workspace.Interaction.PickEntity({ .For = "Door",
                                                   .Admits = [this](EntityId entity) { return entity == Gate; },
                                                   .Take = [&](EntityId entity) { taken = entity; } }));
    Click({ 3.0f, 0.0f, 0.0f });
    EXPECT_EQ(taken, Gate);
}

TEST_F(EntityPickTest, EscapeAnotherToolAndAnotherSelectionEachEndItWithNothingSet)
{
    Ask();
    Escape();
    EXPECT_EQ(InHand(), "select");

    Ask();
    ASSERT_TRUE(Tools().Activate("brush"));
    EXPECT_EQ(InHand(), "brush");
    ASSERT_TRUE(Tools().Activate("select"));

    Ask();
    SelectEntity(Lamp);
    EXPECT_EQ(InHand(), "select") << "before the pointer moves";
    Press({ 0.0f, 0.0f, 0.0f });
    Release({ 0.0f, 0.0f, 0.0f });
    EXPECT_EQ(Workspace.Selection.GetPrimarySelection().Entity, Gate) << "the click is the select tool's";
    EXPECT_FALSE(Target().IsValid()) << "the row it was for is no longer the one shown";
}

TEST_F(EntityPickTest, ItIsNoneOfTheToolsAPersonChooses)
{
    const std::size_t offered = Tools().GetTools().size();
    Ask();
    EXPECT_EQ(Tools().GetTools().size(), offered);
    EXPECT_EQ(Tools().GetActiveIndex(), -1);
    Tools().PutBack();
    Tools().PutBack();
    EXPECT_EQ(InHand(), "select") << "putting back what is not borrowed changes nothing";
}

TEST_F(EntityPickTest, ANewDocumentEndsIt)
{
    Ask();
    const ZoneId second = AddSecondZone();
    ASSERT_TRUE(Workspace.World.SetFocusZone(second));
    EXPECT_EQ(InHand(), "select");
}
