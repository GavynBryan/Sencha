// The particle workbench: emitter edits are steps that undo and redo, the
// selection holds its emitter by key, a dragged field is one step and an
// interruption keeps nothing, fields show where they apply, refusals surface.

#include "ParticleAuthoringFixture.h"

#include "authoring/ParticleEmitterEdits.h"
#include "authoring/ParticleSubtypeAuthoring.h"
#include "data/DataDocumentSheet.h"
#include "data/DataProperties.h"
#include "data/DataSubtypeAuthoring.h"
#include "data/JsonObjectEdit.h"
#include "prompts/PromptQueue.h"

#include <particles/ParticleEffect.h>

#include <algorithm>

namespace
{
const PropertyNode* Find(const std::vector<PropertyNode>& nodes, std::string_view key)
{
    for (const PropertyNode& node : nodes)
    {
        if (node.Key == key)
            return &node;
        if (const PropertyNode* inside = Find(node.Children, key))
            return inside;
    }
    return nullptr;
}

JsonValue& EmitterOf(JsonValue& data, std::size_t index)
{
    return FindMember(data, "emitters")->AsArray()[index];
}

std::vector<std::string> AddChoices(const PropertyNode& node)
{
    for (const PropertyVerb& verb : node.Descriptor.Verbs)
        if (verb.Id == "add")
            return verb.Choices;
    return {};
}

struct ParticleAuthoringTest : ParticleAuthoringFixture
{
    DataSubtypeAuthoringRegistry Authoring;
    std::unique_ptr<DataProperties> Emitter;

    void SetUp() override
    {
        ParticleAuthoringFixture::SetUp();
        RegisterParticleSubtypeAuthoring(Authoring);
        Emitter = std::make_unique<DataProperties>(
            Bench->Documents, [this] { return Bench->Effect(); }, &Authoring,
            [this] { return Bench->SelectedEmitterPath(); });
    }
};
} // namespace

TEST_F(ParticleAuthoringTest, OpeningAnEffectSelectsItsFirstEmitter)
{
    ASSERT_EQ(Bench->Effects().size(), 1u);
    EXPECT_EQ(Bench->Effects().front().AssetPath, kEffect);
    EXPECT_EQ(Bench->SelectedEmitter(), std::optional<std::size_t>(0));
    EXPECT_EQ(Bench->SelectedEmitterPath(), "$.data.emitters[0]");
}

TEST_F(ParticleAuthoringTest, EveryEmitterEditIsOneStepThatUndoesAndRedoes)
{
    struct Case
    {
        const char* Name;
        std::function<bool(JsonValue&)> Change;
        std::size_t Count;
    };
    const Case cases[] = {
        { "add", [](JsonValue& data) { return AddParticleEmitter(data, 0).has_value(); }, 3 },
        { "duplicate", [](JsonValue& data) { return DuplicateParticleEmitter(data, 1).has_value(); }, 3 },
        { "remove", [](JsonValue& data) { return RemoveParticleEmitter(data, 0); }, 1 },
        { "reorder", [](JsonValue& data) { return MoveParticleEmitter(data, 1, -1); }, 2 },
        { "disable", [](JsonValue& data) { return SetParticleEmitterEnabled(data, 1, false); }, 2 },
    };
    for (const Case& test : cases)
    {
        const std::string before = Text();
        ASSERT_TRUE(Bench->Edit(test.Change)) << test.Name;
        const std::string after = Text();
        EXPECT_EQ(ParticleEmitterCount(Data()), test.Count) << test.Name;
        Sources.Undo();
        EXPECT_EQ(Text(), before) << test.Name << " undoes whole, keys minted by it included";
        Sources.Redo();
        EXPECT_EQ(Text(), after) << test.Name;
        Sources.Undo();
    }
    EXPECT_FALSE(Bench->Edit([](JsonValue& data) { return MoveParticleEmitter(data, 0, -1); }))
        << "moving the first earlier is refused";
}

TEST_F(ParticleAuthoringTest, ADuplicateIsKeyedAfreshAndNamedAsACopy)
{
    std::optional<std::size_t> copy;
    ASSERT_TRUE(Bench->Edit([&](JsonValue& data) {
        copy = DuplicateParticleEmitter(data, 1);
        return copy.has_value();
    }));
    ASSERT_EQ(copy, std::optional<std::size_t>(2));
    EXPECT_EQ(ParticleEmitterLabel(Data(), 2), "sparks copy");
    EXPECT_FALSE(ParticleEmitterKey(Data(), 2).empty());
    EXPECT_NE(ParticleEmitterKey(Data(), 2), ParticleEmitterKey(Data(), 1));
}

TEST_F(ParticleAuthoringTest, TheEffectHoldsAtMostItsEmitterLimit)
{
    for (std::size_t added = ParticleEmitterCount(Data()); added < kMaxParticleEmitters; ++added)
        ASSERT_TRUE(Bench->Edit([](JsonValue& data) { return AddParticleEmitter(data, std::nullopt).has_value(); }));
    EXPECT_FALSE(Bench->Edit([](JsonValue& data) { return AddParticleEmitter(data, std::nullopt).has_value(); }));
    EXPECT_FALSE(Bench->Edit([](JsonValue& data) { return DuplicateParticleEmitter(data, 0).has_value(); }));
    EXPECT_TRUE(Bench->Effect()->IsSemanticallyValid()) << "every added emitter compiles";
}

TEST_F(ParticleAuthoringTest, TheSelectionFollowsItsEmitterThroughReorderAndUndo)
{
    ASSERT_TRUE(ParticleEmitterKey(Data(), 1).empty()) << "the fixture's emitters start without keys";
    Bench->SelectEmitter(1);
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) { return MoveParticleEmitter(data, 1, -1); }));
    ASSERT_EQ(Bench->SelectedEmitter(), std::optional<std::size_t>(0)) << "followed by the key the move minted";
    EXPECT_EQ(ParticleEmitterLabel(Data(), 0), "sparks");
    Sources.Undo();
    ASSERT_EQ(Bench->SelectedEmitter(), std::optional<std::size_t>(1)) << "unkeyed again, held by its place";
    EXPECT_EQ(ParticleEmitterLabel(Data(), 1), "sparks");
    Sources.Redo();
    EXPECT_EQ(Bench->SelectedEmitter(), std::optional<std::size_t>(0));

    std::optional<std::size_t> added;
    ASSERT_TRUE(Bench->Edit([&](JsonValue& data) {
        added = AddParticleEmitter(data, std::nullopt);
        return added.has_value();
    }));
    Bench->SelectEmitter(added);
    Sources.Undo();
    EXPECT_FALSE(Bench->SelectedEmitter()) << "an emitter undone away is no longer selected";
}

TEST_F(ParticleAuthoringTest, AFieldDraggedThroughTheSheetIsOneStep)
{
    const std::string before = Text();
    ASSERT_TRUE(Emitter->BeginEdit("$.data.emitters[0].size"));
    for (const char* value : { "0.3, 0.3", "0.4, 0.5", "0.5, 0.6" })
        ASSERT_EQ(Emitter->PreviewEdit("$.data.emitters[0].size", value), PropertyEditResult::Applied);
    ASSERT_EQ(Emitter->CommitEdit("$.data.emitters[0].size", "0.5, 0.7"), PropertyEditResult::Applied);
    EXPECT_DOUBLE_EQ(FindMember(*ParticleEmitterAt(Data(), 0), "size")->AsArray()[1].AsNumber(), 0.7);
    Sources.Undo();
    EXPECT_EQ(Text(), before) << "the whole drag is one step";
    EXPECT_FALSE(Sources.CanUndo());
}

TEST_F(ParticleAuthoringTest, AnInterruptedEditLeavesTheDocumentAsItWas)
{
    const std::string before = Text();
    ASSERT_TRUE(Emitter->BeginEdit("$.data.emitters[1].rate"));
    ASSERT_EQ(Emitter->PreviewEdit("$.data.emitters[1].rate", "80"), PropertyEditResult::Applied);
    ASSERT_NE(Text(), before);
    Sources.CancelEdits();
    EXPECT_EQ(Text(), before) << "Escape, a lost focus and a hidden tab all cancel through the sources";
    EXPECT_FALSE(Sources.CanUndo());

    ASSERT_TRUE(Bench->PreviewEdit([](JsonValue& data) { return SetParticleEmitterEnabled(data, 0, false); }));
    Bench->CancelEdit();
    EXPECT_EQ(Text(), before);
    EXPECT_FALSE(Bench->IsEditing());
    EXPECT_FALSE(Sources.CanUndo());
}

TEST_F(ParticleAuthoringTest, AFieldIsOfferedOnlyWhereItApplies)
{
    Bench->SelectEmitter(0);
    std::vector<PropertyNode> nodes = Emitter->Nodes();
    ASSERT_FALSE(nodes.empty());
    std::vector<std::string> choices = AddChoices(nodes.front());
    EXPECT_EQ(std::ranges::count(choices, "Angle"), 0) << "a point has no cone angle";
    EXPECT_EQ(std::ranges::count(choices, "Radius"), 0) << "nor a sphere's radius";
    EXPECT_EQ(std::ranges::count(choices, "Sort particles"), 1);

    Bench->SelectEmitter(1);
    nodes = Emitter->Nodes();
    EXPECT_NE(Find(nodes, "$.data.emitters[1].angle"), nullptr) << "a cone shows its angle";
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        JsonValue& sparks = EmitterOf(data, 1);
        SetMember(sparks, "shape", JsonValue("sphere"));
        EraseMember(sparks, "angle");
        SetMember(sparks, "additive", JsonValue(1.0));
        return true;
    }));
    nodes = Emitter->Nodes();
    choices = AddChoices(nodes.front());
    EXPECT_EQ(Find(nodes, "$.data.emitters[1].angle"), nullptr);
    EXPECT_EQ(std::ranges::count(choices, "Radius"), 1) << "a sphere offers its radius";
    EXPECT_EQ(std::ranges::count(choices, "Sort particles"), 0) << "a wholly additive emitter is never sorted";
    const PropertyNode* blend = Find(nodes, "$.data.emitters[1].additive");
    ASSERT_NE(blend, nullptr);
    EXPECT_NE(blend->Descriptor.Label.find("Blend"), std::string::npos) << "named for what it does";
}

TEST_F(ParticleAuthoringTest, AColourKeyIsPickedAsAColour)
{
    const DataProperties key(Bench->Documents, [this] { return Bench->Effect(); }, &Authoring,
                             [] { return std::string("$.data.emitters[1].color_over_life[0]"); });
    const PropertyNode* color = Find(key.Nodes(), "$.data.emitters[1].color_over_life[0].color");
    ASSERT_NE(color, nullptr);
    EXPECT_EQ(color->Descriptor.Kind, PropertyKind::Color);
    EXPECT_EQ(color->Value, "1, 0.9, 0.5");
}

TEST_F(ParticleAuthoringTest, ARefusalReachesItsFieldAndTheProblems)
{
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 0), "angle", JsonValue(30.0));
        return true;
    }));
    const DataDocument& effect = *Bench->Effect();
    ASSERT_FALSE(effect.IsSemanticallyValid());
    const auto error = std::ranges::find(effect.ValidationErrors(), std::string("$.data.emitters[0].angle"),
                                         &DataValidationError::Path);
    ASSERT_NE(error, effect.ValidationErrors().end());
    EXPECT_NE(error->Message.find("only a cone"), std::string::npos) << error->Message;

    Bench->SelectEmitter(0);
    const std::vector<PropertyNode> nodes = Emitter->Nodes();
    EXPECT_NE(Find(nodes, "$.data.emitters[0].angle"), nullptr) << "an inapplicable value still shows, to be fixed";
    EXPECT_NE(Find(nodes, "$.data.emitters[0].angle!"), nullptr) << "with its problem beside it";

    PromptQueue prompts;
    DataDocumentSheet sheet(Bench->Documents, prompts, {}, nullptr);
    const std::vector<Problem> problems = sheet.Problems();
    EXPECT_TRUE(std::ranges::any_of(problems, [](const Problem& problem) {
        return problem.Location == "$.data.emitters[0].angle" && problem.Document.has_value();
    }));
}

TEST_F(ParticleAuthoringTest, AnEmittersFieldsAreGroupedAndOnlyEmissionStartsOpen)
{
    Bench->SelectEmitter(1);
    const std::vector<PropertyNode> nodes = Emitter->Nodes();
    ASSERT_EQ(nodes.size(), 1u);
    std::vector<std::string> groups;
    for (const PropertyNode& child : nodes.front().Children)
        if (child.Descriptor.Kind == PropertyKind::Group)
        {
            groups.push_back(child.Descriptor.Label);
            EXPECT_EQ(child.Descriptor.Folded, child.Descriptor.Label != "Emission") << child.Descriptor.Label;
        }
    EXPECT_EQ(groups, (std::vector<std::string>{ "Emission", "Spawn", "Motion", "Over life" }));
    EXPECT_NE(Find(nodes, "$.data.emitters[1].rate"), nullptr) << "a grouped field keeps its path";
    ASSERT_TRUE(Emitter->BeginEdit("$.data.emitters[1].rate"));
    EXPECT_EQ(Emitter->CommitEdit("$.data.emitters[1].rate", "45"), PropertyEditResult::Applied);
}

TEST_F(ParticleAuthoringTest, CurvesEditedInLanesAreLeftOutOfTheCard)
{
    DataSubtypeAuthoringRegistry lanes;
    RegisterParticleSubtypeAuthoring(lanes, ParticleCurveFields::InLanes);
    const DataProperties card(Bench->Documents, [this] { return Bench->Effect(); }, &lanes,
                              [] { return std::string("$.data.emitters[1]"); });
    const std::vector<PropertyNode> nodes = card.Nodes();
    EXPECT_EQ(Find(nodes, "$.data.emitters[1].color_over_life"), nullptr);
    EXPECT_EQ(Find(nodes, "$.data.emitters[1].opacity_over_life"), nullptr);
    EXPECT_EQ(std::ranges::count(AddChoices(nodes.front()), "Size over life"), 0)
        << "nor offered to add: a lane states a curve when a key is added";
    Bench->SelectEmitter(1);
    const std::vector<PropertyNode> fields = Emitter->Nodes();
    EXPECT_NE(Find(fields, "$.data.emitters[1].color_over_life"), nullptr)
        << "shown as fields wherever no lanes edit them";
}

TEST_F(ParticleAuthoringTest, CollisionSettingsAreOfferedOnlyWhereTheyApply)
{
    Bench->SelectEmitter(1);
    std::vector<std::string> choices = AddChoices(Emitter->Nodes().front());
    EXPECT_EQ(std::ranges::count(choices, "Collides"), 1);
    for (const char* label : { "On contact", "Bounciness", "Friction", "Out of rays", "Contact effect", "Contact chance" })
        EXPECT_EQ(std::ranges::count(choices, label), 0) << label << " only once it collides";
    EXPECT_EQ(std::ranges::count(choices, "Turbulence frequency"), 0) << "only once it has turbulence";

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "collides", JsonValue(true));
        SetMember(EmitterOf(data, 1), "turbulence", JsonValue(0.3));
        return true;
    }));
    std::vector<PropertyNode> nodes = Emitter->Nodes();
    choices = AddChoices(nodes.front());
    for (const char* label : { "On contact", "Bounciness", "Friction", "Out of rays", "Contact effect",
                               "Turbulence frequency" })
        EXPECT_EQ(std::ranges::count(choices, label), 1) << label;
    EXPECT_EQ(std::ranges::count(choices, "Contact chance"), 0) << "only with a contact effect";
    const auto collision = std::ranges::find_if(nodes.front().Children, [](const PropertyNode& child) {
        return child.Descriptor.Kind == PropertyKind::Group && child.Descriptor.Label == "Collision";
    });
    ASSERT_NE(collision, nodes.front().Children.end()) << "the collision settings are a group of their own";
    EXPECT_NE(Find(collision->Children, "$.data.emitters[1].collides"), nullptr);

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "on_contact", JsonValue("stop"));
        SetMember(EmitterOf(data, 1), "contact_effect", JsonValue("asset://effects/splash.sdata"));
        return true;
    }));
    nodes = Emitter->Nodes();
    choices = AddChoices(nodes.front());
    EXPECT_EQ(std::ranges::count(choices, "Bounciness"), 0) << "only a bouncing emitter keeps speed off a surface";
    EXPECT_EQ(std::ranges::count(choices, "Friction"), 0);
    EXPECT_EQ(std::ranges::count(choices, "Contact chance"), 1);
    const PropertyNode* effect = Find(nodes, "$.data.emitters[1].contact_effect");
    ASSERT_NE(effect, nullptr);
    EXPECT_EQ(effect->Descriptor.Kind, PropertyKind::Asset) << "picked as a data asset";
    EXPECT_FALSE(effect->Descriptor.Tooltip.empty());
}

TEST_F(ParticleAuthoringTest, FacingAndLevelOfDetailSettingsAreOfferedOnlyWhereTheyApply)
{
    Bench->SelectEmitter(1);
    std::vector<std::string> choices = AddChoices(Emitter->Nodes().front());
    EXPECT_EQ(std::ranges::count(choices, "Facing"), 1);
    EXPECT_EQ(std::ranges::count(choices, "Rotation"), 1) << "a camera-facing quad turns";
    EXPECT_EQ(std::ranges::count(choices, "Stretch"), 0) << "only a quad facing its velocity stretches";
    EXPECT_EQ(std::ranges::count(choices, "Longest stretch"), 0);

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "facing", JsonValue("velocity"));
        return true;
    }));
    std::vector<PropertyNode> nodes = Emitter->Nodes();
    choices = AddChoices(nodes.front());
    EXPECT_EQ(std::ranges::count(choices, "Stretch"), 1);
    EXPECT_EQ(std::ranges::count(choices, "Longest stretch"), 1);
    EXPECT_EQ(std::ranges::count(choices, "Rotation"), 0) << "a quad along its velocity keeps its turn";
    EXPECT_EQ(std::ranges::count(choices, "Spin"), 0);
    const auto look = std::ranges::find_if(nodes.front().Children, [](const PropertyNode& child) {
        return child.Descriptor.Kind == PropertyKind::Group && child.Descriptor.Label == "Look";
    });
    ASSERT_NE(look, nodes.front().Children.end());
    EXPECT_NE(Find(look->Children, "$.data.emitters[1].facing"), nullptr) << "facing is part of how it looks";

    const DataProperties effect(Bench->Documents, [this] { return Bench->Effect(); }, &Authoring,
                                [] { return std::string(); });
    nodes = effect.Nodes();
    ASSERT_FALSE(nodes.empty());
    choices = AddChoices(nodes.front());
    EXPECT_EQ(std::ranges::count(choices, "When unseen"), 1);
    EXPECT_EQ(std::ranges::count(choices, "Far distance"), 1);
    EXPECT_EQ(std::ranges::count(choices, "Far rate"), 0) << "only once it has a far distance";
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(data, "far_distance", JsonValue(30.0));
        return true;
    }));
    nodes = effect.Nodes();
    choices = AddChoices(nodes.front());
    EXPECT_EQ(std::ranges::count(choices, "Far rate"), 1);
    const auto detail = std::ranges::find_if(nodes.front().Children, [](const PropertyNode& child) {
        return child.Descriptor.Kind == PropertyKind::Group && child.Descriptor.Label == "Level of detail";
    });
    ASSERT_NE(detail, nodes.front().Children.end()) << "the effect's level of detail is a group of its own";
    EXPECT_NE(Find(detail->Children, "$.data.far_distance"), nullptr);
    EXPECT_NE(Find(nodes, "$.data.emitters"), nullptr) << "beside the emitters";
}

TEST_F(ParticleAuthoringTest, WhatAnEmitterIsDrawnAsDecidesWhichLookSettingsAreOffered)
{
    Bench->SelectEmitter(1);
    std::vector<std::string> choices = AddChoices(Emitter->Nodes().front());
    EXPECT_EQ(std::ranges::count(choices, "Drawn as"), 1);
    for (const char* label : { "Mesh", "Orient" })
        EXPECT_EQ(std::ranges::count(choices, label), 0) << label << " only for an emitter drawn as meshes";
    for (const char* label : { "Facing", "Flipbook", "Rotation" })
        EXPECT_EQ(std::ranges::count(choices, label), 1) << label << " for a quad";

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "render", JsonValue("ribbon"));
        return true;
    }));
    choices = AddChoices(Emitter->Nodes().front());
    for (const char* label : { "Facing", "Flipbook", "Rotation", "Spin", "Sort particles", "Mesh", "Orient" })
        EXPECT_EQ(std::ranges::count(choices, label), 0) << label << " is nothing a ribbon draws";
    EXPECT_EQ(std::ranges::count(choices, "Additive"), 1) << "a ribbon blends as a quad does";

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "render", JsonValue("mesh"));
        return true;
    }));
    const std::vector<PropertyNode> nodes = Emitter->Nodes();
    choices = AddChoices(nodes.front());
    for (const char* label : { "Mesh", "Orient", "Rotation", "Spin" })
        EXPECT_EQ(std::ranges::count(choices, label), 1) << label << " for a mesh";
    for (const char* label : { "Facing", "Flipbook", "Additive", "Sort particles" })
        EXPECT_EQ(std::ranges::count(choices, label), 0) << label << " is nothing an opaque mesh shows";
    const auto look = std::ranges::find_if(nodes.front().Children, [](const PropertyNode& child) {
        return child.Descriptor.Kind == PropertyKind::Group && child.Descriptor.Label == "Look";
    });
    ASSERT_NE(look, nodes.front().Children.end());
    EXPECT_NE(Find(look->Children, "$.data.emitters[1].render"), nullptr) << "what it is drawn as is how it looks";
}

TEST_F(ParticleAuthoringTest, AMeshEmitterIsOfferedNoOpacityButKeepsOneTheCompilerRefuses)
{
    EXPECT_EQ(std::ranges::count(AddChoices(Emitter->Nodes().front()), "Opacity over life"), 1) << "a quad fades";
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 0), "render", JsonValue("mesh"));
        SetMember(EmitterOf(data, 0), "mesh", JsonValue("asset://meshes/chunk.smesh"));
        SetMember(EmitterOf(data, 1), "render", JsonValue("mesh"));
        SetMember(EmitterOf(data, 1), "mesh", JsonValue("asset://meshes/chunk.smesh"));
        return true;
    }));
    std::vector<PropertyNode> nodes = Emitter->Nodes();
    EXPECT_EQ(std::ranges::count(AddChoices(nodes.front()), "Opacity over life"), 0) << "a mesh particle is opaque";
    EXPECT_EQ(Find(nodes, "$.data.emitters[0].opacity_over_life"), nullptr);

    Bench->SelectEmitter(1);
    nodes = Emitter->Nodes();
    EXPECT_NE(Find(nodes, "$.data.emitters[1].opacity_over_life"), nullptr)
        << "a fade the compiler refuses on a mesh stays shown, so it can be put right";
}
