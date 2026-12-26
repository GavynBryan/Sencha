// The particle workbench: emitter edits are steps that undo and redo, the
// selection holds its emitter by key, a dragged field is one step and an
// interruption keeps nothing, fields show where they apply, refusals surface.

#include "ParticleAuthoringFixture.h"

#include "authoring/ParticleEmitterEdits.h"
#include "authoring/ParticleSubtypeAuthoring.h"
#include "data/DataArrayEdit.h"
#include "data/DataDocumentSheet.h"
#include "data/DataProperties.h"
#include "data/DataSubtypeAuthoring.h"
#include "json/JsonObjectEdit.h"
#include "prompts/PromptQueue.h"

#include <core/json/JsonParser.h>
#include <core/metadata/DataSchema.h>
#include <particles/ParticleEffect.h>

#include <algorithm>
#include <variant>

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

namespace
{
using EmittersChange = std::function<DataArrayEditResult(JsonValue& emitters, const DataFieldSchema& field)>;

DataArrayEditResult AddEmitter(JsonValue& emitters, const DataFieldSchema& field)
{
    return InsertDataArrayElement(emitters, field, emitters.Size(), NewParticleEmitter());
}
} // namespace

TEST_F(ParticleAuthoringTest, EveryEmitterEditIsOneStepThatUndoesAndRedoes)
{
    struct Case
    {
        const char* Name;
        std::function<bool()> Change;
        std::size_t Count;
    };
    const auto emitters = [this](EmittersChange change) {
        return [this, change] { return Bench->EditEmitters(change) == EmitterEditResult::Applied; };
    };
    const Case cases[] = {
        { "add", emitters([](JsonValue& list, const DataFieldSchema& field) {
              return InsertDataArrayElement(list, field, 1, NewParticleEmitter());
          }), 3 },
        { "duplicate", emitters([](JsonValue& list, const DataFieldSchema& field) {
              return DuplicateDataArrayElement(list, field, 1);
          }), 3 },
        { "remove", emitters([](JsonValue& list, const DataFieldSchema&) { return DeleteDataArrayElement(list, 0); }), 1 },
        { "reorder", emitters([](JsonValue& list, const DataFieldSchema&) { return MoveDataArrayElement(list, 1, -1); }),
          2 },
        { "disable",
          [this] { return Bench->Edit([](JsonValue& data) { return SetParticleEmitterEnabled(data, 1, false); }); }, 2 },
    };
    for (const Case& test : cases)
    {
        const std::string before = Text();
        ASSERT_TRUE(test.Change()) << test.Name;
        const std::string after = Text();
        EXPECT_EQ(ParticleEmitterCount(Data()), test.Count) << test.Name;
        Sources.Undo();
        EXPECT_EQ(Text(), before) << test.Name << " undoes whole, keys minted by it included";
        Sources.Redo();
        EXPECT_EQ(Text(), after) << test.Name;
        Sources.Undo();
    }
    EXPECT_EQ(Bench->EditEmitters([](JsonValue& list, const DataFieldSchema&) {
        return MoveDataArrayElement(list, 0, -1);
    }), EmitterEditResult::OutOfRange) << "moving the first earlier is refused";
}

TEST_F(ParticleAuthoringTest, ADuplicateIsKeyedAfresh)
{
    ASSERT_EQ(Bench->EditEmitters([](JsonValue& list, const DataFieldSchema& field) {
        return DuplicateDataArrayElement(list, field, 1);
    }), EmitterEditResult::Applied);
    EXPECT_EQ(ParticleEmitterLabel(Data(), 2), "sparks") << "named as the emitter it copies";
    EXPECT_FALSE(ParticleEmitterKey(Data(), 2).empty());
    EXPECT_NE(ParticleEmitterKey(Data(), 2), ParticleEmitterKey(Data(), 1));
}

TEST_F(ParticleAuthoringTest, TheEffectHoldsAtMostItsEmitterLimit)
{
    for (std::size_t added = ParticleEmitterCount(Data()); added < kMaxParticleEmitters; ++added)
        ASSERT_EQ(Bench->EditEmitters(AddEmitter), EmitterEditResult::Applied);
    EXPECT_EQ(Bench->EditEmitters(AddEmitter), EmitterEditResult::Full);
    EXPECT_EQ(Bench->EditEmitters([](JsonValue& list, const DataFieldSchema& field) {
        return DuplicateDataArrayElement(list, field, 0);
    }), EmitterEditResult::Full);
    EXPECT_TRUE(Bench->Effect()->IsSemanticallyValid()) << "every added emitter compiles";
}

TEST_F(ParticleAuthoringTest, ARefusedEmitterEditSaysWhyItWasRefused)
{
    const auto duplicate = [](std::size_t index) {
        return [index](JsonValue& list, const DataFieldSchema& field) {
            return DuplicateDataArrayElement(list, field, index);
        };
    };
    EXPECT_EQ(Bench->EditEmitters(duplicate(5)), EmitterEditResult::OutOfRange) << "no emitter there";
    ParticleEffectWorkbench closed(Store, { Root });
    EXPECT_EQ(closed.EditEmitters(AddEmitter), EmitterEditResult::NoEffect);
    for (std::size_t added = ParticleEmitterCount(Data()); added < kMaxParticleEmitters; ++added)
        ASSERT_EQ(Bench->EditEmitters(AddEmitter), EmitterEditResult::Applied);
    EXPECT_EQ(Bench->EditEmitters(duplicate(0)), EmitterEditResult::Full);

    const std::string limit = EmitterEditRefusalText(EmitterEditResult::Full);
    EXPECT_NE(limit.find(std::to_string(kMaxParticleEmitters)), std::string::npos) << limit;
    for (const EmitterEditResult other :
         { EmitterEditResult::NoEffect, EmitterEditResult::NoSchema, EmitterEditResult::OutOfRange })
    {
        const std::string text = EmitterEditRefusalText(other);
        EXPECT_FALSE(text.empty());
        EXPECT_NE(text, limit) << "only a full effect is told of the limit";
    }
}

// The data sheet's own verbs, as the Data workspace offers them, keep the same limit.
TEST_F(ParticleAuthoringTest, TheDataSheetsDuplicateRefusesPastTheEmitterLimit)
{
    DataProperties sheet(Bench->Documents, [this] { return Bench->Effect(); }, &Authoring);
    for (std::size_t added = ParticleEmitterCount(Data()); added + 1 < kMaxParticleEmitters; ++added)
        ASSERT_EQ(Bench->EditEmitters(AddEmitter), EmitterEditResult::Applied);
    ASSERT_EQ(sheet.Act("$.data.emitters[0]", "duplicate", {}), PropertyEditResult::Applied) << "the last place";
    ASSERT_EQ(ParticleEmitterCount(Data()), kMaxParticleEmitters);
    EXPECT_EQ(sheet.Act("$.data.emitters[0]", "duplicate", {}), PropertyEditResult::Refused);
    EXPECT_EQ(sheet.Act("$.data.emitters", "add", {}), PropertyEditResult::Refused);
    EXPECT_EQ(ParticleEmitterCount(Data()), kMaxParticleEmitters) << "never a ninth the compiler would refuse";
    const std::vector<PropertyNode> nodes = sheet.Nodes();
    const PropertyNode* emitters = Find(nodes, "$.data.emitters");
    ASSERT_NE(emitters, nullptr);
    const auto offers = [](const PropertyNode& node, std::string_view verb) {
        return std::ranges::any_of(node.Descriptor.Verbs,
                                   [&](const PropertyVerb& offered) { return offered.Id == verb; });
    };
    EXPECT_FALSE(offers(*emitters, "add")) << "a full list offers no add";
    const PropertyNode* first = Find(nodes, "$.data.emitters[0]");
    ASSERT_NE(first, nullptr);
    EXPECT_FALSE(offers(*first, "duplicate"));
    EXPECT_TRUE(offers(*first, "delete"));
}

TEST_F(ParticleAuthoringTest, TheSelectionFollowsItsEmitterThroughReorderAndUndo)
{
    ASSERT_TRUE(ParticleEmitterKey(Data(), 1).empty()) << "the fixture's emitters start without keys";
    Bench->SelectEmitter(1);
    ASSERT_EQ(Bench->EditEmitters([](JsonValue& list, const DataFieldSchema&) {
        return MoveDataArrayElement(list, 1, -1);
    }), EmitterEditResult::Applied);
    ASSERT_EQ(Bench->SelectedEmitter(), std::optional<std::size_t>(0)) << "followed by the key the move minted";
    EXPECT_EQ(ParticleEmitterLabel(Data(), 0), "sparks");
    Sources.Undo();
    ASSERT_EQ(Bench->SelectedEmitter(), std::optional<std::size_t>(1)) << "unkeyed again, held by its place";
    EXPECT_EQ(ParticleEmitterLabel(Data(), 1), "sparks");
    Sources.Redo();
    EXPECT_EQ(Bench->SelectedEmitter(), std::optional<std::size_t>(0));

    ASSERT_EQ(Bench->EditEmitters(AddEmitter), EmitterEditResult::Applied);
    Bench->SelectEmitter(ParticleEmitterCount(Data()) - 1);
    Sources.Undo();
    EXPECT_FALSE(Bench->SelectedEmitter()) << "an emitter undone away is no longer selected";
}

TEST_F(ParticleAuthoringTest, TheSubjectIsAnotherOnlyWhenAnotherEmitterIsSelected)
{
    Bench->SelectEmitter(0);
    const std::uint64_t first = Bench->Subject();
    EXPECT_NE(first, 0u);
    const auto applies = [&](const EmittersChange& change) {
        return Bench->EditEmitters(change) == EmitterEditResult::Applied;
    };
    ASSERT_TRUE(applies([](JsonValue& list, const DataFieldSchema&) { return MoveDataArrayElement(list, 0, 1); }));
    ASSERT_EQ(Bench->SelectedEmitter(), 1u);
    Bench->SelectEmitter(1);
    EXPECT_EQ(Bench->Subject(), first) << "keyed by its first edit, and moved by it";

    ASSERT_TRUE(applies([](JsonValue& list, const DataFieldSchema&) { return MoveDataArrayElement(list, 1, -1); }));
    ASSERT_TRUE(applies([](JsonValue& list, const DataFieldSchema&) { return DeleteDataArrayElement(list, 0); }));
    Bench->SelectEmitter(0);
    EXPECT_NE(Bench->Subject(), first) << "another emitter where the deleted one stood";
}

TEST_F(ParticleAuthoringTest, TheSubjectIsAnotherInAnotherEffect)
{
    const std::uint64_t sparks = Bench->Subject();
    WriteEffect("effects/smoke.sdata", kEffectData);
    (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    std::string error;
    ASSERT_TRUE(Bench->Open("asset://effects/smoke.sdata", error)) << error;
    ASSERT_EQ(Bench->SelectedEmitter(), 0u);
    EXPECT_NE(Bench->Subject(), sparks) << "whose first emitter has no key either";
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

// A field that does not apply is hidden at its schema default, and otherwise shows
// only where the compiler refuses what it holds: an idle field keeps its value unseen.
TEST_F(ParticleAuthoringTest, AFieldThatDoesNotApplyIsOfferedExactlyWhereTheCompilerRefusesIt)
{
    const DataSchema* schema = Store.SchemaOf(*Bench->Effect());
    ASSERT_NE(schema, nullptr);
    const DataFieldSchema* fields = ParticleEmitterSchema(*schema);
    ASSERT_NE(fields, nullptr);
    const auto otherThan = [](const DataFieldSchema& field, const JsonValue& value) -> JsonValue {
        if (value.IsBool())
            return JsonValue(!value.AsBool());
        if (value.IsNumber())
        {
            const double highest = field.Numeric.Maximum.value_or(value.AsNumber() + 1.0);
            return JsonValue(value.AsNumber() == highest ? field.Numeric.Minimum.value_or(0.0) : highest);
        }
        for (const DataEnumChoice& choice : field.EnumChoices)
            if (choice.Value != value.AsString())
                return JsonValue(choice.Value);
        return JsonValue("other");
    };
    std::size_t refused = 0;
    std::size_t idle = 0;
    for (const char* context : { R"({ "render": "ribbon", "rate": 10, "lifetime": [1, 1] })",
                                 R"({ "render": "mesh", "rate": 10, "lifetime": [1, 1], "on_contact": "stop" })" })
    {
        const JsonValue base = *JsonParse(context);
        for (const DataFieldSchema& field : fields->Children)
        {
            const ParticleFieldUse use = ParticleEmitterFieldUse(base, field.Key);
            if (std::holds_alternative<std::monostate>(field.Default) || use == ParticleFieldUse::Read)
                continue;
            JsonValue emitter = base;
            const JsonValue fallback = CreateDefaultDataValue(field);
            SetMember(emitter, field.Key, fallback);
            EXPECT_FALSE(IsParticleEmitterFieldOffered(emitter, field.Key)) << field.Key << " at its default";
            SetMember(emitter, field.Key, otherThan(field, fallback));
            EXPECT_EQ(IsParticleEmitterFieldOffered(emitter, field.Key), use == ParticleFieldUse::Refused)
                << field.Key << " off its default";
            ++(use == ParticleFieldUse::Refused ? refused : idle);
        }
    }
    EXPECT_GE(refused, 8u) << "the contexts reach the fields the compiler refuses";
    EXPECT_GE(idle, 4u) << "the contexts reach the fields kept idle";
}

TEST_F(ParticleAuthoringTest, AMeshIsOfferedNoOpacityOverLifeWhileItStaysSolid)
{
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        JsonValue& sparks = EmitterOf(data, 1);
        SetMember(sparks, "render", JsonValue("mesh"));
        SetMember(sparks, "mesh", JsonValue("asset://meshes/chunk.smesh"));
        EraseMember(sparks, "angle");
        SetMember(sparks, "shape", JsonValue("point"));
        SetMember(sparks, "opacity_over_life", *JsonParse(R"([{ "at": 0, "value": 1 }, { "at": 1, "value": 1 }])"));
        return true;
    }));
    Bench->SelectEmitter(1);
    const std::string_view row = "$.data.emitters[1].opacity_over_life";
    EXPECT_FALSE(IsParticleEmitterFieldOffered(*ParticleEmitterAt(Data(), 1), "opacity_over_life"));
    EXPECT_EQ(Find(Emitter->Nodes(), row), nullptr) << "a solid curve changes nothing on an opaque mesh";
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "opacity_over_life",
                  *JsonParse(R"([{ "at": 0, "value": 1 }, { "at": 1, "value": 0 }])"));
        return true;
    }));
    EXPECT_NE(Find(Emitter->Nodes(), row), nullptr) << "a fading curve is refused, so it keeps its row";
}

TEST_F(ParticleAuthoringTest, ARibbonIsOfferedNoBurstsUntilItHoldsOne)
{
    JsonValue ribbon = *JsonParse(R"({ "render": "ribbon", "rate": 10, "lifetime": [1, 1] })");
    EXPECT_FALSE(IsParticleEmitterFieldOffered(ribbon, "bursts"));
    SetMember(ribbon, "bursts", *JsonParse(R"([{ "count": 4 }])"));
    EXPECT_TRUE(IsParticleEmitterFieldOffered(ribbon, "bursts")) << "a refused burst keeps its row";
    EXPECT_TRUE(IsParticleEmitterFieldOffered(*JsonParse(R"({ "rate": 10 })"), "bursts"));
}

TEST_F(ParticleAuthoringTest, AColourKeyIsPickedAsAColour)
{
    const DataProperties key(Bench->Documents, [this] { return Bench->Effect(); }, &Authoring,
                             [] { return std::string("$.data.emitters[1].color_over_life[0]"); });
    const std::vector<PropertyNode> nodes = key.Nodes();
    const PropertyNode* color = Find(nodes, "$.data.emitters[1].color_over_life[0].color");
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
    for (const char* label : { "On contact", "Bounciness", "Friction", "Out of rays", "Contact effect", "Contact mark",
                               "Contact chance" })
        EXPECT_EQ(std::ranges::count(choices, label), 0) << label << " only once it collides";
    EXPECT_EQ(std::ranges::count(choices, "Turbulence frequency"), 0) << "only once it has turbulence";

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "collides", JsonValue(true));
        SetMember(EmitterOf(data, 1), "turbulence", JsonValue(0.3));
        return true;
    }));
    std::vector<PropertyNode> nodes = Emitter->Nodes();
    choices = AddChoices(nodes.front());
    for (const char* label : { "On contact", "Bounciness", "Friction", "Out of rays", "Contact effect", "Contact mark",
                               "Turbulence frequency" })
        EXPECT_EQ(std::ranges::count(choices, label), 1) << label;
    EXPECT_EQ(std::ranges::count(choices, "Contact chance"), 0) << "only with a contact effect or mark";
    const auto collision = std::ranges::find_if(nodes.front().Children, [](const PropertyNode& child) {
        return child.Descriptor.Kind == PropertyKind::Group && child.Descriptor.Label == "Collision";
    });
    ASSERT_NE(collision, nodes.front().Children.end()) << "the collision settings are a group of their own";
    EXPECT_NE(Find(collision->Children, "$.data.emitters[1].collides"), nullptr);

    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "on_contact", JsonValue("stop"));
        SetMember(EmitterOf(data, 1), "contact_mark", JsonValue("asset://marks/burn.sdata"));
        return true;
    }));
    nodes = Emitter->Nodes();
    choices = AddChoices(nodes.front());
    EXPECT_EQ(std::ranges::count(choices, "Bounciness"), 0) << "only a bouncing emitter keeps speed off a surface";
    EXPECT_EQ(std::ranges::count(choices, "Friction"), 0);
    EXPECT_EQ(std::ranges::count(choices, "Contact chance"), 1);
    ASSERT_TRUE(Bench->Edit([](JsonValue& data) {
        SetMember(EmitterOf(data, 1), "contact_effect", JsonValue("asset://effects/splash.sdata"));
        return true;
    }));
    nodes = Emitter->Nodes();
    for (const char* key : { "$.data.emitters[1].contact_effect", "$.data.emitters[1].contact_mark" })
    {
        const PropertyNode* asset = Find(nodes, key);
        ASSERT_NE(asset, nullptr) << key;
        EXPECT_EQ(asset->Descriptor.Kind, PropertyKind::Asset) << key << " is picked as a data asset";
        EXPECT_FALSE(asset->Descriptor.Tooltip.empty()) << key;
    }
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
