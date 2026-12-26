#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "presenters/PropertySheet.h"
#include "presenters/RowControls.h"
#include "properties/SettingProperties.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <vector>

// Property nodes become rows whose control follows what the property is, and a
// row's edit goes back to the source as one begin-commit step by key.
namespace
{
class Settings final : public IPropertySource
{
public:
    std::map<std::string, std::string> Values = { { "shape", "Arch" }, { "segments", "6" }, { "pierce", "false" } };
    std::vector<std::string> Log;

    std::vector<PropertyNode> Nodes() const override
    {
        static constexpr std::array<std::string_view, 2> kShapes = { "Rectangle", "Arch" };
        PropertyNode group;
        group.Key = "carve";
        group.Descriptor.Kind = PropertyKind::Group;
        group.Descriptor.Label = "Carve";
        group.Children = { ChoiceProperty("shape", "Shape", kShapes, Values.at("shape") == "Arch" ? 1 : 0),
                           NumberProperty("segments", "Segments", std::stod(Values.at("segments")), 2, 64, 1),
                           ToggleProperty("pierce", "Pierce", Values.at("pierce") == "true") };
        PropertyNode advanced = NumberProperty("tolerance", "Tolerance", 0.01, 0, 1, 0.001);
        advanced.Descriptor.Advanced = true;
        return { group, advanced };
    }
    bool BeginEdit(std::string_view key) override
    {
        Log.push_back("begin " + std::string(key));
        return true;
    }
    PropertyEditResult PreviewEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override
    {
        Log.push_back("commit " + std::string(key) + "=" + std::string(value));
        Values[std::string(key)] = value;
        return PropertyEditResult::Applied;
    }
    void CancelEdit(std::string_view key) override { Log.push_back("cancel " + std::string(key)); }
};
} // namespace

TEST(PropertySheet, WhatAPropertyIsDecidesItsControl)
{
    Settings settings;
    PropertySheet sheet;
    const std::vector<UiRow> rows = sheet.Present(settings);
    ASSERT_EQ(rows.size(), 4u) << "the group, its three settings, and no advanced one";
    EXPECT_EQ(rows[0].Control, RowControls::Section);
    EXPECT_FALSE(rows[0].Editable);
    EXPECT_EQ(rows[1].Control, RowControls::Choice);
    EXPECT_EQ(rows[1].Choices, (std::vector<std::string>{ "Rectangle", "Arch" }));
    EXPECT_EQ(rows[1].Depth, 1);
    EXPECT_EQ(rows[2].Control, RowControls::Number) << "a number is a box, filled as far as it is between its bounds";
    EXPECT_EQ(rows[2].Number, 6.0);
    EXPECT_EQ(rows[2].Min, 2.0);
    EXPECT_EQ(rows[2].Max, 64.0);
    EXPECT_EQ(rows[3].Control, RowControls::Toggle);

    EXPECT_EQ(sheet.Present(settings, /*everything*/ true).size(), 5u);
}

TEST(PropertySheet, ARowsEditIsOneStepByKey)
{
    Settings settings;
    PropertySheet sheet;
    (void)sheet.Present(settings);

    EXPECT_EQ(sheet.Set(settings, 2, "12"), PropertyEditResult::Applied);
    EXPECT_EQ(settings.Values["segments"], "12");
    EXPECT_EQ(settings.Log, (std::vector<std::string>{ "begin segments", "commit segments=12" }));

    EXPECT_EQ(sheet.Flip(settings, 3), PropertyEditResult::Applied);
    EXPECT_EQ(settings.Values["pierce"], "true");

    EXPECT_EQ(sheet.Set(settings, 1, "Arch"), PropertyEditResult::Unchanged) << "the value it already shows";
    EXPECT_EQ(sheet.Set(settings, 9, "x"), PropertyEditResult::Gone);
}

TEST(PropertySheet, SectionsPresentUnderHeadingsAndEditTheirOwnSource)
{
    Settings first;
    Settings second;
    const PropertySection sections[] = { { .Heading = "First", .Source = &first }, { .Heading = "Second", .Source = &second } };
    PropertySheet sheet;
    const std::vector<UiRow> rows = sheet.Present(sections);
    ASSERT_EQ(rows.size(), 10u) << "a heading and four rows for each";
    EXPECT_EQ(rows[5].Label, "Second");
    EXPECT_EQ(sheet.Set(sections, 8, "40"), PropertyEditResult::Applied);
    EXPECT_EQ(second.Values["segments"], "40");
    EXPECT_EQ(first.Values["segments"], "6");
    EXPECT_EQ(sheet.Set(sections, 5, "x"), PropertyEditResult::Gone) << "a heading holds nothing";
}

TEST(PropertySheet, AFieldHeldWhileTypedCommitsWhenItLetsGo)
{
    Settings settings;
    PropertySheet sheet;
    (void)sheet.Present(settings);
    sheet.Hold(2);
    EXPECT_TRUE(sheet.Holding());
    EXPECT_EQ(sheet.Release(settings, 2, "9"), PropertyEditResult::Applied);
    EXPECT_FALSE(sheet.Holding());
    EXPECT_EQ(settings.Values["segments"], "9");

    sheet.Hold(2);
    sheet.Drop();
    EXPECT_FALSE(sheet.Holding());
    EXPECT_EQ(settings.Values["segments"], "9") << "dropping commits nothing";
}

TEST(PropertySheet, ControlsReportingAsTheyAreLaidOutChangeNothing)
{
    Settings settings;
    PropertySheet sheet;
    (void)sheet.Present(settings);
    // A control made this frame reports where it started, before its value bound.
    EXPECT_EQ(sheet.SetFromControl(settings, 1, UiValue(std::string("Rectangle"))), PropertyEditResult::Unchanged);
    EXPECT_EQ(settings.Values["shape"], "Arch");

    (void)sheet.Present(settings);
    EXPECT_EQ(sheet.SetFromControl(settings, 1, UiValue(std::string("Rectangle"))), PropertyEditResult::Applied);
    EXPECT_EQ(settings.Values["shape"], "Rectangle");
}

namespace
{
class Names final : public IPropertySource
{
public:
    std::vector<std::string> Offered = { "Speed" };
    std::string Value = "Speed";
    std::vector<std::string> Log;

    std::vector<PropertyNode> Nodes() const override
    {
        PropertyNode fact = TextProperty("fact", "Fact", Value);
        fact.Descriptor.Kind = PropertyKind::Choice;
        fact.Descriptor.Choices = Offered;
        return { fact };
    }
    bool BeginEdit(std::string_view) override { return true; }
    PropertyEditResult PreviewEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override
    {
        Log.push_back(std::string(key) + "=" + std::string(value));
        Value = value;
        return PropertyEditResult::Applied;
    }
    void CancelEdit(std::string_view) override {}
};
} // namespace

// A drop-down offered other options under the same key settles on its value
// anew: the option it reports while it does is not a person choosing one.
TEST(PropertySheet, ADropDownWhoseOptionsChangedSettlesBeforeItEdits)
{
    Names names;
    PropertySheet sheet;
    (void)sheet.Present(names);
    (void)sheet.Present(names);
    names.Offered = { "Grounded", "Speed" };
    (void)sheet.Present(names);
    EXPECT_EQ(sheet.SetFromControl(names, 0, UiValue(std::string("Grounded"))), PropertyEditResult::Unchanged);
    EXPECT_TRUE(names.Log.empty());

    (void)sheet.Present(names);
    EXPECT_EQ(sheet.SetFromControl(names, 0, UiValue(std::string("Grounded"))), PropertyEditResult::Applied);
    EXPECT_EQ(names.Value, "Grounded");
}

// What can be done about a property is offered beside it, never as a pile of
// rows after it: its verbs, the cross that takes it away, and the catalog
// actions it names that can run now. A group worth knowing about but not worth
// reading every time starts closed and stays as it was left.
namespace
{
class Body final : public IPropertySource
{
public:
    std::vector<std::string> Log;
    bool Folded = false;

    std::vector<PropertyNode> Nodes() const override
    {
        PropertyNode body{ .Key = "body", .Descriptor = { .Kind = PropertyKind::Group, .Label = "Body" } };
        body.Descriptor.Verbs = { { .Id = "reset", .Label = "Reset" },
                                  { .Id = "remove", .Label = "Remove", .Removes = true } };
        body.Descriptor.Actions = { "body.bake", "body.export", "body.weld", "body.split", "body.locked" };
        body.Descriptor.Folded = Folded;
        body.Children = { NumberProperty("body/mass", "Mass", 2.0, 0.0, -1.0, 0.1) };
        return { body };
    }
    bool BeginEdit(std::string_view) override { return true; }
    PropertyEditResult PreviewEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    PropertyEditResult CommitEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    void CancelEdit(std::string_view) override {}
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view) override
    {
        Log.push_back(std::string(verb) + " " + std::string(key));
        return PropertyEditResult::Applied;
    }
};

class Actions
{
public:
    Actions()
    {
        for (const char* id : { "body.bake", "body.export", "body.weld", "body.split", "body.locked" })
            (void)Catalog.Define({ .Id = id, .Label = std::string("Do ") + id, .Category = "Body" });
        for (const char* id : { "body.export", "body.weld", "body.split" })
            Context.Claim(id, { .Invoke = [this, id] { Ran.push_back(id); } });
        Context.Claim("body.locked", { .Invoke = [] {}, .Enabled = [] { return false; } });
        Layer = Stack.Push(Context, ActionRank::Workspace);
    }

    ActionCatalog Catalog;
    ActionContext Context;
    ActionContextStack Stack;
    ActionContextStack::Layer Layer;
    std::vector<std::string> Ran;
};
} // namespace

TEST(PropertySheet, WhatCanBeDoneAboutAGroupIsBesideItsHeadingAndRemovalIsMarked)
{
    Body body;
    PropertySheet sheet;
    const std::vector<UiRow> rows = sheet.Present(body);
    ASSERT_EQ(rows.size(), 2u) << "the heading and its field; no rows of verbs";
    ASSERT_EQ(rows[0].Verbs.size(), 2u) << "without a catalog, no actions are offered";
    EXPECT_FALSE(rows[0].Verbs[0].Removes);
    EXPECT_TRUE(rows[0].Verbs[1].Removes);
    EXPECT_TRUE(sheet.Removes(0, "remove"));
    EXPECT_EQ(sheet.LabelOf(0), "Body");

    EXPECT_EQ(sheet.Act(body, 0, "remove"), PropertyEditResult::Applied);
    EXPECT_EQ(sheet.Act(body, 0, "explode"), PropertyEditResult::Gone) << "a verb the row does not offer";
    EXPECT_EQ(body.Log, (std::vector<std::string>{ "remove body" }));
}

TEST(PropertySheet, AGroupsActionsAreARowInsideItOfferedOnlyWhileTheyCanRunAndAtMostThree)
{
    Body body;
    Actions actions;
    PropertySheet sheet;
    sheet.OfferActions(actions.Catalog, actions.Stack);
    std::vector<UiRow> rows = sheet.Present(body);
    ASSERT_EQ(rows.size(), 3u) << "the heading, its actions, its field";
    std::vector<std::string> offered;
    for (const UiRowVerb& verb : rows[0].Verbs)
        offered.push_back(verb.Key);
    EXPECT_EQ(offered, (std::vector<std::string>{ "reset", "remove" })) << "the heading keeps its own verbs alone";

    offered.clear();
    for (const UiRowVerb& verb : rows[1].Verbs)
        offered.push_back(verb.Key);
    EXPECT_EQ(offered, (std::vector<std::string>{ "body.export", "body.weld", "body.split" }))
        << "unclaimed and disabled actions are not offered, and three is all there is room for";
    EXPECT_EQ(rows[1].Control, RowControls::Action);
    EXPECT_EQ(rows[1].Depth, 1);
    EXPECT_EQ(rows[1].Verbs[0].Label, "Do body.export");
    EXPECT_NE(rows[1].Key, rows[0].Key);

    EXPECT_EQ(sheet.Act(body, 1, "body.weld"), PropertyEditResult::Applied);
    EXPECT_EQ(actions.Ran, (std::vector<std::string>{ "body.weld" }));
    EXPECT_TRUE(body.Log.empty()) << "an action is the catalog's to run, not the source's";
    EXPECT_EQ(sheet.Set(body, 1, "anything"), PropertyEditResult::Gone) << "the actions are no value to set";
    EXPECT_EQ(sheet.IndexOf("body"), 0u);

    sheet.Fold(0);
    rows = sheet.Present(body);
    ASSERT_EQ(rows.size(), 1u) << "closed, the group shows neither its actions nor its fields";
    EXPECT_EQ(rows[0].Verbs.size(), 2u);
}

TEST(PropertySheet, AFoldedGroupShowsItsHeadingAloneAndStaysAsItWasLeft)
{
    Body body;
    body.Folded = true;
    PropertySheet sheet;
    std::vector<UiRow> rows = sheet.Present(body);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].Value, "closed");
    EXPECT_FALSE(rows[0].Expanded);

    sheet.Fold(0);
    rows = sheet.Present(body);
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].Value, "open");
    EXPECT_EQ(sheet.Present(body).size(), 2u) << "opened by hand, it stays open";

    sheet.Fold(1);
    EXPECT_EQ(sheet.Present(body).size(), 2u) << "a field does not fold";
}

// A vector is its numbers side by side, each named; one standing for several
// shows nothing; and one number set keeps the others -- through its own key
// where the source has one, or the whole vector where it does not.
namespace
{
class Places final : public IPropertySource
{
public:
    bool Keyed = true;
    std::string Offset = "1, 2, 3";
    std::vector<std::string> Log;

    std::vector<PropertyNode> Nodes() const override
    {
        static constexpr double kOffset[] = { 1, 2, 3 };
        PropertyNode offset = VectorProperty("offset", "Offset", kOffset);
        offset.Value = Offset;
        if (Keyed)
            for (std::size_t i = 0; i < 3; ++i)
                offset.Children.push_back({ .Key = "offset[" + std::to_string(i) + "]",
                                            .Descriptor = { .Kind = PropertyKind::Number,
                                                            .Label = std::string(1, static_cast<char>('A' + i)) },
                                            .Value = i == 1 ? "" : std::to_string(i + 1),
                                            .Mixed = i == 1 });
        return { offset };
    }
    bool BeginEdit(std::string_view) override { return true; }
    PropertyEditResult PreviewEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override
    {
        Log.push_back(std::string(key) + "=" + std::string(value));
        return PropertyEditResult::Applied;
    }
    void CancelEdit(std::string_view) override {}
};
} // namespace

TEST(PropertySheet, AVectorIsItsNumbersSideBySideEachSetOnItsOwn)
{
    Places places;
    const PropertySection sections[] = { { .Heading = {}, .Source = &places } };
    PropertySheet sheet;
    std::vector<UiRow> rows = sheet.Present(sections);
    ASSERT_EQ(rows.size(), 1u) << "its numbers are not rows of their own";
    EXPECT_EQ(rows[0].Control, RowControls::Vector);
    EXPECT_EQ(rows[0].Choices, (std::vector<std::string>{ "A", "B", "C" }));
    EXPECT_EQ(rows[0].Parts, (std::vector<std::string>{ "1", "", "3" })) << "the one standing for several shows nothing";
    EXPECT_EQ(sheet.EditKeyOf(0, 1), "offset[1]");
    EXPECT_EQ(sheet.SetElement(sections, 0, 1, "7"), PropertyEditResult::Applied);

    places.Keyed = false;
    rows = sheet.Present(sections);
    EXPECT_EQ(rows[0].Choices, (std::vector<std::string>{ "X", "Y", "Z" }));
    EXPECT_EQ(rows[0].Parts, (std::vector<std::string>{ "1", "2", "3" }));
    EXPECT_TRUE(sheet.EditKeyOf(0, 1).empty());
    EXPECT_EQ(sheet.SetElement(sections, 0, 2, "9"), PropertyEditResult::Applied);
    EXPECT_EQ(places.Log, (std::vector<std::string>{ "offset[1]=7", "offset=1, 2, 9" }));
}

namespace
{
class Holdings final : public IPropertySource
{
public:
    std::vector<PropertyNode> Nodes() const override
    {
        return { { .Key = "mesh", .Descriptor = { .Kind = PropertyKind::Asset, .Label = "Mesh" },
                   .Value = "asset://meshes/baked/brush_14_fd676.smesh" },
                 { .Key = "material", .Descriptor = { .Kind = PropertyKind::Asset, .Label = "Material" } } };
    }
    bool BeginEdit(std::string_view) override { return true; }
    PropertyEditResult PreviewEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    PropertyEditResult CommitEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    void CancelEdit(std::string_view) override {}
};
} // namespace

TEST(PropertySheet, AnAssetReadsAsItsFileNameAndKeepsItsPath)
{
    Holdings holdings;
    PropertySheet sheet;
    const std::vector<UiRow> rows = sheet.Present(holdings);
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].Control, RowControls::Asset);
    EXPECT_EQ(rows[0].Value, "asset://meshes/baked/brush_14_fd676.smesh") << "the path is what a pick compares";
    EXPECT_EQ(rows[0].Parts, (std::vector<std::string>{ "brush_14_fd676.smesh" }));
    EXPECT_TRUE(rows[1].Parts.empty()) << "nothing held reads as none";
}

namespace
{
class Curve final : public ReadOnlyPropertySource
{
public:
    explicit Curve(std::string samples = "0, 1, 2, 4, 2, 1, 0")
        : Samples(std::move(samples))
    {
    }
    [[nodiscard]] std::vector<PropertyNode> Nodes() const override
    {
        return { PropertyNode{ .Key = "arc",
                               .Descriptor = { .Kind = PropertyKind::Plot, .Label = "Arc", .ReadOnly = true },
                               .Value = Samples } };
    }

private:
    std::string Samples;
};
} // namespace

TEST(PropertySheet, APlottedValueIsALineThatReachesTheTopAtItsLargestAndNothingToEdit)
{
    PropertySheet sheet;
    Curve curve;
    const std::vector<UiRow> rows = sheet.Present(curve);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows.front().Control, RowControls::Plot);
    EXPECT_FALSE(rows.front().Editable);
    EXPECT_TRUE(rows.front().Value.empty()) << "the samples are drawn, not read out";
    ASSERT_EQ(rows.front().Parts.size(), 1u);
    const std::string& line = rows.front().Parts.front();
    EXPECT_TRUE(line.starts_with("0,1 ")) << line;
    EXPECT_NE(line.find(" 0.5,0 "), std::string::npos) << "the largest sample, halfway along: " << line;
    EXPECT_TRUE(line.ends_with(" 1,1")) << line;
}

TEST(PropertySheet, OnePlottedValueIsStillALine)
{
    PropertySheet sheet;
    Curve one("3");
    const std::vector<UiRow> rows = sheet.Present(one);
    ASSERT_EQ(rows.size(), 1u);
    ASSERT_EQ(rows.front().Parts.size(), 1u);
    EXPECT_TRUE(rows.front().Parts.front().starts_with("0,0 0.01")) << rows.front().Parts.front();
}

namespace
{
class Reference final : public IPropertySource
{
public:
    std::vector<PropertyNode> Nodes() const override
    {
        PropertyNode holder = EntityReferenceProperty("holder", "Holder", "00000000000c4e57", "The world");
        holder.Reading = "Chest \xC2\xB7 Cellar";
        return { holder, EntityReferenceProperty("target", "Target", "", "None") };
    }
    std::vector<EntityReferenceChoice> ReferenceChoices(std::string_view key) const override
    {
        if (key != "holder")
            return {};
        return { { .Value = "00000000000c4e57", .Label = "Chest", .Place = "Cellar" } };
    }
    bool BeginEdit(std::string_view) override { return true; }
    PropertyEditResult PreviewEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    PropertyEditResult CommitEdit(std::string_view, std::string_view) override { return PropertyEditResult::Applied; }
    void CancelEdit(std::string_view) override {}
};
} // namespace

TEST(PropertySheet, AnEntityReferenceReadsAsItsTargetAndAsksItsSourceForChoices)
{
    Reference reference;
    PropertySheet sheet;
    const std::vector<PropertySection> sections{ { .Source = &reference } };
    const std::vector<UiRow> rows = sheet.Present(sections);
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].Control, RowControls::Entity);
    EXPECT_EQ(rows[0].Value, "00000000000c4e57") << "the identity is what a pick compares";
    EXPECT_EQ(rows[0].Parts, (std::vector<std::string>{ "Chest \xC2\xB7 Cellar" }));
    EXPECT_EQ(rows[1].Parts, (std::vector<std::string>{ "None" })) << "nothing held reads as the field's none";
    ASSERT_EQ(rows[0].Verbs.size(), 1u);
    EXPECT_EQ(rows[0].Verbs.front().Key, EntityReferenceVerbs::Clear);
    EXPECT_TRUE(rows[1].Verbs.empty());

    const std::vector<EntityReferenceChoice> choices = sheet.ReferenceChoicesOf(sections, 0);
    ASSERT_EQ(choices.size(), 1u);
    EXPECT_EQ(choices.front().Label, "Chest");
    EXPECT_TRUE(sheet.ReferenceChoicesOf(sections, 1).empty());
}

namespace
{
class Element final : public ReadOnlyPropertySource
{
public:
    std::vector<std::string> Log;

    std::vector<PropertyNode> Nodes() const override
    {
        PropertyNode element{ .Key = "list[1]", .Descriptor = { .Kind = PropertyKind::Group, .Label = "Second" } };
        element.Descriptor.Verbs = { { .Id = "duplicate", .Label = "Duplicate" },
                                     { .Id = "delete", .Label = "Delete", .Removes = true },
                                     { .Id = "up", .Label = "Move earlier" },
                                     { .Id = "kind", .Label = "Kind", .Choices = { "A", "B" } },
                                     { .Id = "add", .Label = "Add" } };
        return { element };
    }
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override
    {
        Log.push_back(std::string(verb) + " " + std::string(key) + " " + std::string(choice));
        return PropertyEditResult::Applied;
    }
};
} // namespace

TEST(PropertySheet, SeveralVerbsAreGatheredUnderOneControlAndEachIsStillChosenAndRun)
{
    Element element;
    PropertySheet sheet;
    const std::vector<UiRow> rows = sheet.Present(element);
    ASSERT_EQ(rows.size(), 1u) << "no row of buttons under the element";
    std::vector<std::string> offered;
    for (const UiRowVerb& verb : rows[0].Verbs)
        offered.push_back(verb.Key);
    EXPECT_EQ(offered, (std::vector<std::string>{ "kind", "add", std::string(kMoreVerbs), "delete" }))
        << "a verb asking for a choice and add keep their own controls; removal comes last";
    const PropertyVerb* more = sheet.VerbOf(0, kMoreVerbs);
    ASSERT_NE(more, nullptr);
    EXPECT_EQ(more->Choices, (std::vector<std::string>{ "Duplicate", "Move earlier" }));
    EXPECT_FALSE(sheet.Removes(0, kMoreVerbs));

    EXPECT_EQ(sheet.Act(element, 0, kMoreVerbs, "up"), PropertyEditResult::Applied);
    EXPECT_EQ(sheet.Act(element, 0, kMoreVerbs, ""), PropertyEditResult::Gone) << "the gathering control does nothing itself";
    EXPECT_EQ(sheet.Act(element, 0, kMoreVerbs, std::string(kMoreVerbs)), PropertyEditResult::Gone);
    EXPECT_EQ(sheet.Act(element, 0, "duplicate"), PropertyEditResult::Applied) << "a gathered verb's id still runs it";
    EXPECT_EQ(element.Log, (std::vector<std::string>{ "up list[1] ", "duplicate list[1] " }));
}

TEST(PropertySheet, SteppingARowKeepsItsTwoArrowsBesideWhateverElseItOffers)
{
    const std::vector<PropertyVerb> verbs{ { .Id = std::string(kPreviousVerb), .Label = "The one before" },
                                           { .Id = std::string(kNextVerb), .Label = "The next" },
                                           { .Id = "split", .Label = "Split" } };
    std::vector<std::string> offered;
    for (const PropertyVerb& verb : OfferedVerbs(verbs))
        offered.push_back(verb.Id);
    EXPECT_EQ(offered, (std::vector<std::string>{ std::string(kPreviousVerb), std::string(kNextVerb), "split" }));
}
