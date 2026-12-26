#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "actions/ContextMenuModel.h"
#include "properties/PropertySource.h"

#include <gtest/gtest.h>

#include <map>

// The wheel for what the pointer is on: it aims first, then offers the
// selection's choices as fans with the one in effect marked, its actions --
// the first few on their own, the rest in a fan -- and the full sheet; the hub
// reads out what it is. A choice is made on the selection as it is then.
namespace
{
class LightSource final : public IPropertySource
{
public:
    [[nodiscard]] std::vector<PropertyNode> Nodes() const override
    {
        PropertyNode type{ .Key = "type", .Descriptor = { .Kind = PropertyKind::Choice, .Label = "Type",
                                                          .Choices = { "Point", "Spot", "Area" } },
                           .Value = Values.at("type") };
        PropertyNode shadows{ .Key = "shadows", .Descriptor = { .Kind = PropertyKind::Toggle, .Label = "Shadows" },
                              .Value = Values.at("shadows") };
        PropertyNode range{ .Key = "range", .Descriptor = { .Kind = PropertyKind::Number, .Label = "Range" },
                            .Value = "8" };
        PropertyNode material{ .Key = "material",
                               .Descriptor = { .Kind = PropertyKind::Asset, .Label = "Material",
                                               .Asset = AssetType::Material },
                               .Value = Values.at("material") };
        PropertyNode hidden{ .Key = "bake", .Descriptor = { .Kind = PropertyKind::Choice, .Label = "Bake",
                                                            .Choices = { "a", "b" }, .Advanced = true },
                             .Value = "a" };
        return { type, shadows, range, material, hidden };
    }
    bool BeginEdit(std::string_view key) override { return Values.contains(std::string(key)); }
    PropertyEditResult PreviewEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override
    {
        Values[std::string(key)] = std::string(value);
        ++Commits;
        return PropertyEditResult::Applied;
    }
    void CancelEdit(std::string_view) override {}

    std::map<std::string, std::string> Values{ { "type", "Spot" }, { "shadows", "true" },
                                               { "material", "asset://materials/old.smat" } };
    int Commits = 0;
};

class ContextMenuModelTest : public ::testing::Test
{
protected:
    ContextMenuModelTest()
    {
        for (const char* id : { "a.one", "a.two", "a.three", "a.four", "a.five", "a.off", "details", "browse" })
            (void)Catalog.Define({ .Id = id, .Label = id, .Category = "Test" });
        for (const char* id : { "a.one", "a.two", "a.three", "a.four", "a.five", "details", "browse" })
            Context.Claim(id, { .Invoke = [this, id] { Invoked.push_back(id); } });
        Context.Claim("a.off", { .Invoke = [] {}, .Enabled = [] { return false; } });
        Layer = Stack.Push(Context, ActionRank::Workspace);
    }

    [[nodiscard]] WorkspaceSelectionFacet Selected()
    {
        if (!Selecting)
            return {};
        return { .Title = "lamp_03",
                 .Actions = { "a.one", "a.off", "a.two", "a.three", "a.four", "a.five" },
                 .ActionLabels = OwnLabels,
                 .Sections = {},
                 .Details = { { .Heading = "Light", .Source = &Light } } };
    }

    [[nodiscard]] int IndexOf(const ContextMenuModel& model, std::string_view label) const
    {
        for (int i = 0; i < model.Count(); ++i)
            if (model.Item(i).Label == label)
                return i;
        return -1;
    }

    ActionCatalog Catalog;
    ActionContext Context;
    ActionContextStack Stack;
    ActionContextStack::Layer Layer;
    LightSource Light;
    bool Selecting = true;
    std::map<std::string, std::string> OwnLabels;
    std::vector<std::string> Invoked;
    Vec2d AimedAt{ -1.0f, -1.0f };
    ContextMenuModel Model{ { .Aim = [this](Vec2d pointer) { AimedAt = pointer; },
                              .Selection = [this] { return Selected(); },
                              .Actions = [this] { return &Stack; },
                              .Details = "details",
                              .Recent =
                                  [](AssetType) {
                                      return std::vector<ContextMenuModel::AssetChoice>{
                                          { .Path = "asset://materials/brick.smat", .Label = "brick", .Image = "swatch:brick" },
                                          { .Path = "asset://materials/tile.smat", .Label = "tile" } };
                                  },
                              .Browse = [](AssetType) { return std::string("browse"); } },
                            Catalog };
};
} // namespace

TEST_F(ContextMenuModelTest, ItAimsThenOffersChoicesActionsAndTheSheet)
{
    Model.Opening(Vec2d(320.0f, 200.0f));
    EXPECT_EQ(AimedAt, Vec2d(320.0f, 200.0f));

    const int type = IndexOf(Model, "Type");
    ASSERT_GE(type, 0);
    ASSERT_EQ(Model.Variants(type).size(), 3u);
    EXPECT_EQ(Model.ActiveVariant(type), 1) << "the choice in effect is marked";
    const int shadows = IndexOf(Model, "Shadows");
    ASSERT_GE(shadows, 0);
    EXPECT_EQ(Model.Variants(shadows)[Model.ActiveVariant(shadows)].Label, "On");
    EXPECT_EQ(IndexOf(Model, "Bake"), -1) << "advanced settings stay in the sheet";

    EXPECT_GE(IndexOf(Model, "a.one"), 0);
    EXPECT_EQ(IndexOf(Model, "a.off"), -1) << "what cannot be done now is not offered";
    const int rest = IndexOf(Model, "Actions");
    ASSERT_GE(rest, 0);
    EXPECT_EQ(Model.Variants(rest).size(), 2u) << "past the first three, the actions share a fan";
    EXPECT_EQ(Model.Item(Model.Count() - 1).Label, "More…");

    const std::vector<std::string> summary = Model.Summary();
    ASSERT_GE(summary.size(), 2u);
    EXPECT_EQ(summary[0], "lamp_03");
    EXPECT_EQ(summary[1], "Type  Spot");
}

TEST_F(ContextMenuModelTest, AChoiceIsOneEditAndAnActionIsPerformed)
{
    // One choice per opening, as the gesture makes one.
    Model.Opening({});
    Model.Select(IndexOf(Model, "Type"), 0);
    EXPECT_EQ(Light.Values["type"], "Point");
    EXPECT_EQ(Light.Commits, 1);

    Model.Opening({});
    Model.Select(IndexOf(Model, "Type"), 0);
    EXPECT_EQ(Light.Commits, 1) << "the option already in effect is no change";

    Model.Opening({});
    Model.Select(IndexOf(Model, "Shadows"), -1);
    EXPECT_EQ(Light.Commits, 1) << "a release on a choice's own petal chooses nothing";

    Model.Opening({});
    Model.Select(IndexOf(Model, "a.two"), -1);
    Model.Opening({});
    Model.Select(IndexOf(Model, "Actions"), 1);
    Model.Opening({});
    Model.Select(Model.Count() - 1, -1);
    EXPECT_EQ(Invoked, (std::vector<std::string>{ "a.two", "a.five", "details" }));
}

TEST_F(ContextMenuModelTest, AnActionReadsAsWhatItDoesToThisSelection)
{
    OwnLabels["a.two"] = "Two of Them";
    Model.Opening({});
    EXPECT_GE(IndexOf(Model, "a.one"), 0);
    EXPECT_GE(IndexOf(Model, "Two of Them"), 0);
    EXPECT_EQ(IndexOf(Model, "a.two"), -1);
}

TEST_F(ContextMenuModelTest, NothingSelectedLeavesTheWheelShut)
{
    Selecting = false;
    Model.Opening({});
    EXPECT_EQ(Model.Count(), 0);
    EXPECT_TRUE(Model.Summary().empty());
}

TEST_F(ContextMenuModelTest, AnAssetIsChosenFromWhatIsToHandOrBrowsedFor)
{
    Model.Opening({});
    const int material = IndexOf(Model, "Material");
    ASSERT_GE(material, 0);
    const std::span<const IRadialMenuModel::MenuItem> fan = Model.Variants(material);
    ASSERT_EQ(fan.size(), 4u) << "what is on it now, what is to hand, and browsing";
    EXPECT_EQ(Model.ActiveVariant(material), 0) << "what is on it now, though not to hand, is marked";
    EXPECT_EQ(fan[1].Label, "brick");
    EXPECT_EQ(fan[1].Image, "swatch:brick");
    EXPECT_EQ(fan[3].Label, "Browse\u2026");

    Model.Select(material, 1);
    EXPECT_EQ(Light.Values["material"], "asset://materials/brick.smat");

    // Now on the face and to hand, it is offered once.
    Model.Opening({});
    const int again = IndexOf(Model, "Material");
    ASSERT_EQ(Model.Variants(again).size(), 3u);
    EXPECT_EQ(Model.ActiveVariant(again), 0);
    Model.Select(again, 2);
    EXPECT_EQ(Invoked, (std::vector<std::string>{ "browse" }));
    EXPECT_EQ(Light.Values["material"], "asset://materials/brick.smat");
}

namespace
{
class HolderSource final : public ReadOnlyPropertySource
{
public:
    [[nodiscard]] std::vector<PropertyNode> Nodes() const override
    {
        PropertyNode holder = EntityReferenceProperty("holder", "Holder", "00000000000c4e57", "The world");
        holder.Reading = "Chest \xC2\xB7 Cellar";
        return { holder };
    }
};
} // namespace

TEST_F(ContextMenuModelTest, AnEntityReferenceReadsAsItsTargetAndIsLeftToTheSheet)
{
    HolderSource holder;
    ContextMenuModel model{ { .Aim = {},
                              .Selection =
                                  [&] {
                                      return WorkspaceSelectionFacet{
                                          .Title = "arrows", .Sections = { { .Heading = "Held", .Source = &holder } } };
                                  },
                              .Actions = {},
                              .Details = {} },
                            Catalog };
    model.Opening({});
    const std::vector<std::string> summary = model.Summary();
    ASSERT_EQ(summary.size(), 2u);
    EXPECT_EQ(summary[1], "Holder  Chest \xC2\xB7 Cellar") << "a reference read out as its raw identity";
    EXPECT_EQ(IndexOf(model, "Holder"), -1) << "a reference is picked on the sheet, not from a fan";
}
