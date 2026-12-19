// Picking a prop up and putting it down with one key, from authored data alone, and what is told
// when a carry ends by itself (docs/gameplay/carrying.md).

#include "UseHarness.h"

#include <carry/BodyCarry.h>
#include <carry/CarryHold.h>
#include <carry/CarryVerbs.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/PhysicsBodyLink.h>
#include <physics/components/RigidBody.h>

namespace
{
// The example in docs/gameplay/carrying.md.
constexpr std::string_view kUseOrDrop = R"({
    "input_default": {"action": "use"},
    "prediction": "none",
    "phases": [{
        "key": "use", "name": "Use or drop",
        "enter": [
            {"key": "use", "op": "invoke", "verb": "interact.use",
             "when": {"key": "free", "not": {"key": "carrying", "query":
                 {"name": "carry.carrying", "arguments": {"carrier": {"port": "actor"}}}}},
             "arguments": {"activator": {"port": "actor"}, "range": {"const": 2.5}}},
            {"key": "drop", "op": "invoke", "verb": "carry.drop",
             "when": {"key": "full", "query":
                 {"name": "carry.carrying", "arguments": {"carrier": {"port": "actor"}}}},
             "arguments": {"carrier": {"port": "actor"}}}
        ],
        "then": [{"key": "done", "to": "end"}]
    }]
})";

constexpr std::string_view kPickUp = R"({
    "pick_up": {"on": "interact.use", "sequence": {"conditions": [], "commands": [
        {"verb": "carry.take", "arguments": {"carrier": {"port": "activator"}, "body": {"port": "self"}}}]}},
    "ended": {"on": "carry.ended", "sequence": {"conditions": [], "commands": [
        {"verb": "test.mark", "arguments": {"value": {"const": 7}, "who": {"port": "carrier"}, "why": {"port": "reason"}}}]}}
})";

struct CarryHarness : UseHarness
{
    CarryHarness()
        : UseHarness({ .Ability = std::string(kUseOrDrop) })
    {
        Prop = Usable(Ahead(0.0f, 1.8f), kPickUp);
        Entities().AddComponent<RigidBody>(Prop, RigidBody{ .Mass = 8.0f });
        Step();
    }

    [[nodiscard]] bool Carries() { return CarriedBy(Entities(), Pawn) == Prop; }
    EntityId Prop;
};
} // namespace

TEST(CarryUse, OneKeyPicksAPropUpAndPutsItDownFromDataAlone)
{
    CarryHarness harness;
    harness.Use();
    ASSERT_TRUE(harness.Carries());
    harness.Steps(60);
    const PhysicsBodyId body = std::as_const(harness.Entities()).TryGet<PhysicsBodyLink>(harness.Prop)->Body;
    EXPECT_NEAR(harness.Physics().GetBodyTransform(body).Position.Y, kEyeHeight, 0.02f);

    harness.Use();
    EXPECT_FALSE(harness.Carries()) << "the same key puts it down, and does not take it again";
    EXPECT_EQ(harness.Carry->HeldCount(), 0u);
    harness.Steps(5);
    EXPECT_LT(harness.Physics().GetBodyTransform(body).Position.Y, kEyeHeight - 0.02f);
    EXPECT_TRUE(harness.Marks.empty()) << "a drop is not an ending by itself";
}

TEST(CarryUse, AnEndingIsToldOnceToBothWithTheReason)
{
    CarryHarness harness;
    harness.Entities().AddComponent<Responses>(harness.Pawn, Responses{});
    const std::optional<JsonValue> parsed = JsonParse(R"({"ended": {"on": "carry.ended", "sequence": {"conditions": [],
        "commands": [{"verb": "test.mark", "arguments": {"value": {"const": 9}, "who": {"port": "body"}, "why": {"port": "reason"}}}]}}})");
    ASSERT_TRUE(parsed && SetResponseBindings(harness.Entities(), harness.Pawn, *parsed));
    harness.Use();
    ASSERT_TRUE(harness.Carries());

    harness.Entities().TryGet<RigidBody>(harness.Prop)->Motion = BodyMotion::Kinematic;
    harness.Steps(5);
    EXPECT_FALSE(harness.Carries());
    ASSERT_EQ(harness.Marks.size(), 2u);
    for (const Mark& mark : harness.Marks)
    {
        EXPECT_EQ(mark.Who, mark.Value == 7.0 ? harness.Pawn : harness.Prop);
        EXPECT_EQ(mark.Why, "gone");
    }
    EXPECT_NE(harness.Marks[0].Value, harness.Marks[1].Value);
}

TEST(CarryUse, ACarryThatCanNeverBeginIsToldOnceAsGone)
{
    CarryHarness harness;
    harness.Entities().AddComponent<Responses>(harness.Pawn, Responses{});
    const std::optional<JsonValue> parsed = JsonParse(R"({"ended": {"on": "carry.ended", "sequence": {"conditions": [],
        "commands": [{"verb": "test.mark", "arguments": {"value": {"const": 9}, "who": {"port": "body"}, "why": {"port": "reason"}}}]}}})");
    ASSERT_TRUE(parsed && SetResponseBindings(harness.Entities(), harness.Pawn, *parsed));
    // As a save or a level may say it: a spring with no frequency never holds anything.
    BodyCarry carry{ .Distance = 1.0f, .Frequency = 0.0f, .Damping = 1.0f, .MaxForce = 1500.0f, .MaxTorque = 200.0f,
                     .BreakDistance = 1.0f };
    carry.Body = MakePersistableRef(harness.Entities(), harness.Prop);
    harness.Entities().AddComponent<BodyCarry>(harness.Pawn, carry);

    harness.Steps(60);
    EXPECT_FALSE(harness.Carries());
    EXPECT_EQ(std::as_const(harness.Entities()).TryGet<BodyCarry>(harness.Pawn)->Body, PersistableRef{});
    ASSERT_EQ(harness.Marks.size(), 2u) << "told to both, and only once";
    for (const Mark& mark : harness.Marks)
        EXPECT_EQ(mark.Why, "gone");
}

TEST(CarryUse, ABodyPulledAwaySaysSo)
{
    CarryHarness harness;
    harness.Use();
    ASSERT_TRUE(harness.Carries());
    harness.Steps(30);
    // Fixed to the world, it cannot follow.
    const PhysicsBodyId body = std::as_const(harness.Entities()).TryGet<PhysicsBodyLink>(harness.Prop)->Body;
    const PhysicsConstraintId nailed = harness.Physics().AddFixedConstraint(
        { .A = JointEnd::World(), .B = body, .BInA = harness.Physics().GetBodyTransform(body) });
    ASSERT_TRUE(nailed.IsValid());
    harness.Look(3.0f);
    harness.Steps(60);
    EXPECT_FALSE(harness.Carries());
    ASSERT_EQ(harness.Marks.size(), 1u);
    EXPECT_EQ(harness.Marks[0].Why, "too_far");
}

TEST(CarryUse, AClientNeitherTakesNorDrops)
{
    CarryHarness harness;
    harness.BecomeClient();
    harness.Use();
    EXPECT_FALSE(harness.Carries());
    EXPECT_FALSE(harness.Entities().HasComponent<BodyCarry>(harness.Pawn));
}
