// How long ago an agent last did something, by the tags its tactics carry.

#include "DecisionAgentWorld.h"

#include <logic/decision/TacticClocks.h>

#include <gtest/gtest.h>

#include <array>
#include <format>
#include <string>

namespace
{
    constexpr GameplayTagId kLeap{ 1 };
    constexpr GameplayTagId kAttack{ 2 };
    const std::array kLeapingAttack{ kLeap, kAttack };

    // "act" is an attack the agent makes while eager; "idle" is nothing in particular.
    struct AttackingAgent : DecisionAgentWorld
    {
        EntityId Self;
        GameplayTagId Attack;

        AttackingAgent()
        {
            Attack = Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.attack").value_or(GameplayTagId{});
            LetAbilitiesLast();
            ActAlso(R"(, "tags": ["test.attack"])");
            Self = Agent();
        }

        [[nodiscard]] float SinceAttack() const { return Decisions.SecondsSinceTactic(Self, Attack).value_or(-1.0f); }
    };
}

TEST(TacticClocks, ATagCountsFromTheEndOfTheTacticThatCarriedIt)
{
    TacticClocks clocks;
    EXPECT_EQ(clocks.SecondsSince(kLeap), kNeverSeconds);
    clocks.Begin(kLeapingAttack);
    clocks.Advance(2.0f);
    EXPECT_EQ(clocks.SecondsSince(kLeap), kNeverSeconds) << "its own start ruled it out";
    EXPECT_TRUE(clocks.IsRunning(kAttack));
    clocks.End();
    EXPECT_FALSE(clocks.IsRunning(kAttack));
    EXPECT_EQ(clocks.SecondsSince(kLeap), 0.0f);
    EXPECT_TRUE(clocks.RanUntilNow(kAttack));
    clocks.Advance(0.5f);
    EXPECT_FALSE(clocks.RanUntilNow(kAttack));
    clocks.Begin({ &kAttack, 1 });
    clocks.End();
    EXPECT_FLOAT_EQ(clocks.SecondsSince(kLeap), 0.5f) << "another tactic's end restarted it";
    EXPECT_EQ(clocks.SecondsSince(kAttack), 0.0f);
    EXPECT_EQ(clocks.SecondsSince(GameplayTagId{}), kNeverSeconds);
}

TEST(TacticClocks, OneThatNeverRanLeavesItsClockAsItWas)
{
    TacticClocks clocks;
    clocks.Begin({ &kLeap, 1 });
    clocks.End();
    clocks.Advance(3.0f);
    clocks.Begin({ &kLeap, 1 });
    clocks.Withdraw();
    EXPECT_FLOAT_EQ(clocks.SecondsSince(kLeap), 3.0f);
}

TEST(TacticClocks, PastTheMostTagsTheOneEndedLongestAgoIsForgotten)
{
    TacticClocks clocks;
    for (std::uint32_t tag = 1; tag <= kMostTacticTags; ++tag)
    {
        const GameplayTagId carried{ tag };
        clocks.Begin({ &carried, 1 });
        clocks.End();
        clocks.Advance(1.0f);
    }
    EXPECT_FLOAT_EQ(clocks.SecondsSince(GameplayTagId{ 1 }), static_cast<float>(kMostTacticTags)) << "all of them fit";
    const GameplayTagId oneMore{ kMostTacticTags + 1 };
    clocks.Begin({ &oneMore, 1 });
    clocks.End();
    EXPECT_EQ(clocks.SecondsSince(oneMore), 0.0f);
    EXPECT_EQ(clocks.SecondsSince(GameplayTagId{ 1 }), kNeverSeconds);
    EXPECT_LT(clocks.SecondsSince(GameplayTagId{ 2 }), kNeverSeconds);
}

TEST(TacticClocks, AnAgentCountsFromWhenItTurnedToSomethingElse)
{
    AttackingAgent world;
    world.StepWithAbilities(60);
    ASSERT_EQ(world.StateOf(world.Self).Option, 0u) << world.Agents->Describe(world.Self);
    EXPECT_EQ(world.SinceAttack(), kNeverSeconds);
    EXPECT_TRUE(world.Decisions.RunningTactic(world.Self, world.Attack).value_or(false));
    world.Mood.Eager = 0.0f;
    world.StepWithAbilities(60);
    ASSERT_EQ(world.StateOf(world.Self).Option, 1u) << world.Agents->Describe(world.Self);
    const float since = world.SinceAttack();
    EXPECT_LE(since, 1.0f);
    world.StepWithAbilities(60);
    EXPECT_NEAR(world.SinceAttack() - since, 1.0f, 0.02f);
    ForgetDecisionPlace(world.Entities, world.Self);
    EXPECT_GT(world.SinceAttack(), since) << "crossing to another place made it forget what it did";
    EXPECT_LT(world.SinceAttack(), kNeverSeconds);
}

TEST(TacticClocks, AProfileWithMoreTagsThanAreKeptIsReported)
{
    for (const std::size_t tags : { kMostTacticTags, kMostTacticTags + 1 })
    {
        DecisionAgentWorld world;
        // Each tactic carries some of them.
        std::array<std::string, 2> carried;
        for (std::size_t tag = 0; tag < tags; ++tag)
        {
            const std::string name = std::format("test.kind_{}", tag);
            (void)world.Entities.GetResource<GameplayTagRegistry>().RegisterTag(name);
            std::string& list = carried[tag % 2];
            list += std::format(R"({}"{}")", list.empty() ? "" : ", ", name);
        }
        world.ActAlso(std::format(R"(, "tags": [{}])", carried[0]));
        world.IdleAlso(std::format(R"(, "tags": [{}])", carried[1]));
        (void)world.Agent();
        world.Step(60);
        EXPECT_EQ(world.Log.Errors().empty(), tags == kMostTacticTags) << tags;
    }
}
