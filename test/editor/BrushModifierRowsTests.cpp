#include "WorkspaceFixture.h"

#include "authoring/BrushModifierRows.h"
#include "authoring/ComponentPropertySource.h"
#include "brush/BrushModifier.h"
#include "brush/BrushOps.h"
#include "document/BrushComponents.h"
#include "properties/PropertyMoveVerbs.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <variant>

// Modifiers are an open set: every kind the stack knows is offered from one
// menu that says what each does, and each reads and edits through its own
// presentation, so a new kind is never a new branch here.
namespace
{
class BrushModifierRowsTest : public WorkspaceTest
{
protected:
    void SetUp() override
    {
        WorkspaceTest::SetUp();
        Brush = AddBrush({ 0, 0, 0 });
        SelectEntity(Brush);
    }

    [[nodiscard]] const PropertyNode* Find(std::string_view key) const
    {
        static std::vector<PropertyNode> nodes;
        nodes = Components.Nodes();
        const auto search = [&](const auto& self, const std::vector<PropertyNode>& level) -> const PropertyNode* {
            for (const PropertyNode& node : level)
            {
                if (node.Key == key)
                    return &node;
                if (const PropertyNode* found = self(self, node.Children))
                    return found;
            }
            return nullptr;
        };
        return search(search, nodes);
    }

    EntityId Brush{};
    ComponentPropertySource Components{ Workspace.World, Workspace.Selection, Commands,
                                        Workspace.Affordances->Registry() };
};
} // namespace

TEST(BrushModifierRows, EveryKindIsNamedAndSaysWhatItDoes)
{
    for (const BrushModifierKindInfo& kind : BrushModifierKinds())
    {
        const ModifierKindText text =
            std::visit([](const auto& params) { return ModifierText(params); }, kind.MakeDefault().Params);
        EXPECT_FALSE(text.Label.empty()) << kind.JsonKey;
        EXPECT_FALSE(text.Description.empty()) << kind.JsonKey;
    }
}

TEST_F(BrushModifierRowsTest, TheMenuOffersEveryKindWithWhatItDoes)
{
    const PropertyNode* stack = Find("brush:stack");
    ASSERT_NE(stack, nullptr);
    const auto add = std::ranges::find(stack->Descriptor.Verbs, "add", &PropertyVerb::Id);
    ASSERT_NE(add, stack->Descriptor.Verbs.end());
    EXPECT_EQ(add->Choices.size(), BrushModifierKinds().size());
    EXPECT_EQ(add->ChoiceNotes.size(), add->Choices.size());
}

TEST_F(BrushModifierRowsTest, AChosenKindIsAddedAsOneStepAndReadsAsItself)
{
    ASSERT_EQ(Components.Act("brush:stack", "add", "Array"), PropertyEditResult::Applied);
    const PropertyNode* row = Find("brush:m0");
    ASSERT_NE(row, nullptr);
    EXPECT_TRUE(row->Descriptor.Label.starts_with("Array")) << row->Descriptor.Label;
    const auto remove = std::ranges::find(row->Descriptor.Verbs, "remove", &PropertyVerb::Id);
    ASSERT_NE(remove, row->Descriptor.Verbs.end());
    EXPECT_TRUE(remove->Removes);

    ASSERT_TRUE(Components.BeginEdit("brush:m0.count"));
    EXPECT_EQ(Components.CommitEdit("brush:m0.count", "4"), PropertyEditResult::Applied);
    EXPECT_NE(Find("brush:m0")->Descriptor.Label.find("\xC3\x97" "4"), std::string::npos);

    Commands.Undo();
    Commands.Undo();
    EXPECT_EQ(Find("brush:m0"), nullptr) << "undoing both leaves the stack as it was";
}

TEST_F(BrushModifierRowsTest, CleanupIsAChoiceThatSetsAndClearsTheBrushCookSettingsAsOneStepEach)
{
    const auto settings = [&]() -> const BrushCookSettings* {
        return Scene().GetRegistry().Components.TryGetIfRegistered<BrushCookSettings>(Brush);
    };
    const auto set = [&](std::string_view key, std::string_view value) {
        EXPECT_TRUE(Components.BeginEdit(key));
        return Components.CommitEdit(key, value);
    };
    const PropertyNode* cleanup = Find("brush:cleanup");
    ASSERT_NE(cleanup, nullptr);
    EXPECT_EQ(cleanup->Value, "Main");
    EXPECT_EQ(settings(), nullptr) << "a brush with the defaults carries nothing";
    EXPECT_EQ(Find("brush_cook"), nullptr) << "no group of its own: the brush rows present it";

    EXPECT_EQ(set("brush:cleanup", "Detail"), PropertyEditResult::Applied);
    ASSERT_NE(settings(), nullptr);
    EXPECT_EQ(settings()->Cleanup, BrushCleanup::Detail);
    EXPECT_EQ(set("brush:cleanup", "Main"), PropertyEditResult::Applied);
    EXPECT_EQ(settings(), nullptr) << "back to the defaults, the component goes";
    EXPECT_EQ(set("brush:cleanup", "Nowhere"), PropertyEditResult::Refused);
    Commands.Undo();
    ASSERT_NE(settings(), nullptr);
    EXPECT_EQ(settings()->Cleanup, BrushCleanup::Detail);
    Commands.Undo();
    EXPECT_EQ(settings(), nullptr);
}

TEST_F(BrushModifierRowsTest, SeveralBrushesShowMixedValuesAndChangeTogetherAsOneStep)
{
    const EntityId other = AddBrush({ 4, 0, 0 });
    BrushCookSettings box;
    box.Collision = BrushCollision::Box;
    Scene().GetRegistry().Components.AddComponent(other, box);
    Select({ SelectableRef::EntitySelection(Registry(), Brush), SelectableRef::EntitySelection(Registry(), other) });

    const PropertyNode* collision = Find("brush:collision");
    ASSERT_NE(collision, nullptr) << "the cook rows show for several brushes";
    EXPECT_TRUE(collision->Mixed);
    EXPECT_FALSE(Find("brush:visible")->Mixed);
    EXPECT_EQ(Find("brush:visible")->Value, "true");

    EXPECT_TRUE(Components.BeginEdit("brush:visible"));
    EXPECT_EQ(Components.CommitEdit("brush:visible", "false"), PropertyEditResult::Applied);
    const World& world = Scene().GetRegistry().Components;
    EXPECT_FALSE(world.TryGet<BrushCookSettings>(Brush)->VisibleInGame);
    EXPECT_FALSE(world.TryGet<BrushCookSettings>(other)->VisibleInGame);
    EXPECT_EQ(world.TryGet<BrushCookSettings>(other)->Collision, BrushCollision::Box) << "only the row edited changes";
    Commands.Undo();
    EXPECT_FALSE(world.HasComponent<BrushCookSettings>(Brush));
    EXPECT_TRUE(world.TryGet<BrushCookSettings>(other)->VisibleInGame);
}

TEST_F(BrushModifierRowsTest, ANewGroupIsMadeAndJoinedInOneStep)
{
    const EntityId other = AddBrush({ 4, 0, 0 });
    Select({ SelectableRef::EntitySelection(Registry(), Brush), SelectableRef::EntitySelection(Registry(), other) });
    const PropertyNode* cleanup = Find("brush:cleanup");
    ASSERT_NE(cleanup, nullptr);
    const std::string make = cleanup->Descriptor.Choices.back();
    EXPECT_TRUE(Components.BeginEdit("brush:cleanup"));
    EXPECT_EQ(Components.CommitEdit("brush:cleanup", make), PropertyEditResult::Applied);

    const EditorDocument& document = Workspace.ActiveDocument();
    ASSERT_EQ(document.GetCleanupGroups().Groups.size(), 1u);
    const CleanupGroup group = document.GetCleanupGroups().Groups.front();
    const World& world = Scene().GetRegistry().Components;
    for (const EntityId brush : { Brush, other })
    {
        EXPECT_EQ(world.TryGet<BrushCookSettings>(brush)->Cleanup, BrushCleanup::Group);
        EXPECT_EQ(world.TryGet<BrushCookSettings>(brush)->Group, group.Id);
    }
    EXPECT_EQ(Find("brush:cleanup")->Value, group.Name);
    EXPECT_NE(std::ranges::find(Find("brush:cleanup")->Descriptor.Choices, group.Name),
              Find("brush:cleanup")->Descriptor.Choices.end());

    Commands.Undo();
    EXPECT_TRUE(document.GetCleanupGroups().Groups.empty());
    EXPECT_FALSE(world.HasComponent<BrushCookSettings>(Brush));
    EXPECT_FALSE(world.HasComponent<BrushCookSettings>(other));
}

TEST_F(BrushModifierRowsTest, AModifierMovesAsEveryListsElementDoes)
{
    ASSERT_EQ(Components.Act("brush:stack", "add", "Array"), PropertyEditResult::Applied);
    ASSERT_EQ(Components.Act("brush:stack", "add", "Mirror"), PropertyEditResult::Applied);
    const auto labels = [this](std::string_view key) {
        std::vector<std::string> named;
        for (const PropertyVerb& verb : Find(key)->Descriptor.Verbs)
            named.push_back(verb.Label);
        return named;
    };
    EXPECT_EQ(labels("brush:m0"), (std::vector<std::string>{ "Move later", "Remove" }));
    EXPECT_EQ(labels("brush:m1"), (std::vector<std::string>{ "Move earlier", "Remove" }));

    EXPECT_EQ(Components.Act("brush:m1", std::string(kMoveEarlierVerb), {}), PropertyEditResult::Applied);
    EXPECT_TRUE(Find("brush:m0")->Descriptor.Label.starts_with("Mirror")) << Find("brush:m0")->Descriptor.Label;
    EXPECT_EQ(Components.Act("brush:m0", std::string(kMoveEarlierVerb), {}), PropertyEditResult::Refused)
        << "the first cannot move earlier";
}

TEST_F(BrushModifierRowsTest, ACutterRowSaysWhatItCutsAndThatApplyBakesATargetsModifiers)
{
    BrushModifier array;
    ArrayModifier params;
    params.Placement = ArrayPlacement::ConstantOffset;
    params.Count = 2;
    params.Offset = { 0, 0, 3 };
    array.Params = params;
    Scene().SetBrushModifiers(Brush, { array });
    BrushModifier subtract;
    subtract.Params = SubtractModifier{};
    const EntityId cutter = Scene().CreateBrushFromMesh(Transform3f::Translation({ 0.5f, 0, 0 }),
                                                        BrushOps::MakeBox({ 0.3f, 0.3f, 0.3f }), { subtract });
    Scene().RefreshDerivedTransforms();
    (void)Scene().TryGetBrushPieces(Brush);
    SelectEntity(cutter);

    const PropertyNode* cuts = Find("brush:m0.cuts");
    ASSERT_NE(cuts, nullptr);
    EXPECT_EQ(cuts->Value, "1 brush");
    const PropertyNode* apply = Find("brush:m0.apply");
    ASSERT_NE(apply, nullptr);
    EXPECT_NE(apply->Value.find("modifiers"), std::string::npos) << apply->Value;
}
