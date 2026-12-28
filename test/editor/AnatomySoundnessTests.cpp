// Whatever is done to a body, in whatever order and from however broken a file: the game loads it, or the card says why
// it does not.

#include "AnatomyStudio.h"

#include <functional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace
{
struct AnatomySoundnessTest : ::testing::Test, AnatomyStudio
{
    AnatomySoundnessTest() : AnatomyStudio("sencha_anatomy_soundness") {}

    std::size_t Any(std::size_t count) { return count == 0 ? 0 : Chance() % count; }

    void PickAny()
    {
        if (!Parts().Parts.empty())
            Pick(Parts().Parts[Any(Parts().Parts.size())].Name);
    }

    void KeepAny()
    {
        const std::vector<std::size_t>& ghosts = Body->Reading().Ghosts;
        if (!ghosts.empty())
            Body->Take({ .What = AnatomyHit::Kind::Guess, .Index = ghosts[Any(ghosts.size())] });
    }

    void HangFromAny()
    {
        const std::vector<PropertyNode> nodes = On->Joint.Nodes();
        if (const PropertyNode* holder = NodeOf(nodes, "holder"); holder != nullptr && !holder->Descriptor.Choices.empty())
            (void)Set(On->Joint, "holder", holder->Descriptor.Choices[Any(holder->Descriptor.Choices.size())]);
    }

    void DragAnyKnobShut()
    {
        const std::optional<std::size_t> part = Body->PickedPart();
        if (!part)
            return;
        const std::vector<ValueHandle> handles =
            HandlesOfPart(*Body->Posed(), Body->Reading(), *part, Body->PickedShape(), View(), {});
        if (handles.empty() || !Body->Editing.Begin())
            return;
        AnatomyJoint shut = Parts().Parts[*part].Joint;
        Body->PreviewPart(*part, [&](AnatomyPart& at) {
            SetJointLimit(at.Joint, &AnatomyJoint::MinTurn, 0.0f);
            SetJointLimit(at.Joint, &AnatomyJoint::MaxTurn, 0.0f);
            shut = at.Joint;
        });
        Body->CommitPart(*part, [&](AnatomyPart& at) { at.Joint = shut; });
    }

    // Everything the cards and the stage can do, with whatever is picked.
    std::vector<std::pair<const char*, std::function<void()>>> Acts()
    {
        return {
            { "pick", [this] { PickAny(); } },
            { "keep one", [this] { KeepAny(); } },
            { "keep all", [this] { (void)On->Whole.Act("ghosts", "keep", {}); } },
            { "remove", [this] { Body->RemovePicked(); } },
            { "hang", [this] { HangFromAny(); } },
            { "split", [this] { (void)On->Shape.Act("split", "split", {}); } },
            { "take a shape away", [this] { (void)On->Shape.Act("remove", "remove", {}); } },
            { "widen", [this] { (void)On->Part.Act("widen", "widen", {}); } },
            { "back to the guess", [this] { (void)On->Part.Act("edited", "guess", {}); } },
            { "mend", [this] { (void)On->Part.Act("problem", "mend", {}); } },
            { "join", [this] { (void)On->Problems.Act("join", "join", {}); } },
            { "hinge", [this] { (void)Set(On->Joint, "bends", "Hinge"); } },
            { "cone", [this] { (void)Set(On->Joint, "bends", "Cone"); } },
            { "stiff", [this] { (void)Set(On->Joint, "bends", "Stiff"); } },
            { "type no turn on", [this] { (void)Set(On->Joint, "turn.max", "0"); } },
            { "type no turn back", [this] { (void)Set(On->Joint, "turn.min", "0"); } },
            { "drag shut", [this] { DragAnyKnobShut(); } },
            { "type no width", [this] { (void)Set(On->Shape, "shape.radius", "0"); } },
            { "make a box", [this] { (void)Set(On->Shape, "shape.shape", "Box"); } },
            { "type a sliver", [this] { (void)Set(On->Shape, "shape.size", "0.0001 0.2 0.2"); } },
            { "slide", [this] {
                 const std::vector<AnatomyFit>& fits = Body->Character().Fits;
                 (void)Set(On->Whole, "fineness", std::to_string(fits[Any(fits.size())].Parts.size()));
             } },
            { "mirror", [this] {
                 Body->Sides = Body->Sides == AnatomySides::Both ? AnatomySides::One : AnatomySides::Both;
             } },
            { "undo", [this] { Undo(); } },
        };
    }

    // The rows that say the game uses none of it.
    bool CardSaysItIsNotUsed()
    {
        return TextOf(On->Problems, "refused") + TextOf(On->Problems, "faults") + TextOf(On->Problems, "loose") != "";
    }

    void ExpectLoadedOrSaid()
    {
        if (Body->Subject.Document() == nullptr)
            return;
        const std::string refused = LoaderRefuses();
        EXPECT_EQ(refused.empty(), !CardSaysItIsNotUsed()) << refused;
        for (const AnatomyPart& part : Parts().Parts)
            ASSERT_LT(part.HangsFrom, static_cast<std::int16_t>(Parts().Parts.size())) << part.Name;
        EXPECT_FALSE(Body->Subject.Document()->IsEditing());
    }

    void Walk(int steps)
    {
        const auto acts = Acts();
        std::string trail;
        for (int step = 0; step < steps && !HasFailure(); ++step)
        {
            const auto& [name, act] = acts[Any(acts.size())];
            trail += std::string(trail.empty() ? "" : ", ") + name;
            SCOPED_TRACE(trail);
            if (Any(2) == 0)
                PickAny();
            act();
            Show();
            ExpectLoadedOrSaid();
        }
    }

    std::mt19937 Chance{ 20261225 };
};
} // namespace

TEST_F(AnatomySoundnessTest, EveryActFromNothingLeavesABodyThatLoadsOrIsSaidNotTo)
{
    Walk(120);
}

TEST_F(AnatomySoundnessTest, EveryActOnAFullBodyLeavesOneThatLoadsOrIsSaidNotTo)
{
    KeepAll();
    Pick("chest");
    (void)Body->Editing.Step(ChangePart(Body->Character(), Parts(), *Body->PickedPart(), [&](AnatomyPart& chest) {
        chest.Shapes.resize(kMostBodyParts - Parts().Parts.size() - 1, AnatomyShape(chest.Shapes.front()));
    }, AnatomySides::One));
    ASSERT_EQ(ShapeCount(Parts()), kMostBodyParts - 2);
    Walk(120);
}

TEST_F(AnatomySoundnessTest, EveryActOnABodyBrokenByHandLeavesOneThatLoadsOrIsSaidNotTo)
{
    using Break = std::function<void(JsonValue& data)>;
    const std::pair<const char*, Break> breaks[] = {
        { "a ring of three", [this](JsonValue& data) { *WrittenPart(data, "thigh_l").Find("hangs_from") = "foot_l"; } },
        { "a ring of all", [this](JsonValue& data) {
             WrittenPart(data, "pelvis").AsObject().emplace_back("hangs_from", "head");
         } },
        { "itself", [this](JsonValue& data) { *WrittenPart(data, "chest").Find("hangs_from") = "chest"; } },
        { "a shut hinge", [this](JsonValue& data) {
             *WrittenPart(data, "shin_l").Find("joint") = *JsonParse(R"({ "type": "hinge", "axis": [1, 0, 0] })");
         } },
        { "no shapes", [this](JsonValue& data) { WrittenPart(data, "head").Find("shapes")->AsArray().clear(); } },
        { "too many shapes", [this](JsonValue& data) {
             JsonValue::Array& shapes = WrittenPart(data, "chest").Find("shapes")->AsArray();
             shapes.resize(kMostBodyParts + 1, JsonValue(shapes.front()));
         } },
        { "a holder that is not there", [this](JsonValue& data) {
             *WrittenPart(data, "foot_r").Find("hangs_from") = "boot";
         } },
    };
    const std::size_t fineness = Body->Subject.Fineness();
    for (const auto& [name, broken] : breaks)
    {
        SCOPED_TRACE(name);
        KeepAll();
        WriteByHand(broken);
        EXPECT_NE(LoaderRefuses(), "");
        ExpectLoadedOrSaid();
        Walk(40);
        if (HasFailure())
            return;
        while (Documents.Sources.CanUndo())
            Documents.Sources.Undo();
        Body->Sides = AnatomySides::Both;
        Body->Subject.SetFineness(fineness);
        Show();
    }
}
