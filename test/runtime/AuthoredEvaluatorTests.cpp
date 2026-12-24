#include <authored/AuthoredEvaluator.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <authored/AuthoredQueryRegistry.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/geometry/3d/Transform3d.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <array>
#include <numbers>
#include <optional>
#include <vector>

// What a compiled value or condition comes to, whoever offers the values.

namespace
{
// Offers its values by index; one past them is not known.
class ListedInputs final : public AuthoredInputs
{
public:
    AuthoredReading Find(std::uint16_t input, AuthoredValue&) const override
    {
        if (input >= Values.size())
            return AuthoredReading::NotKnown();
        return Values[input].IsNone() ? AuthoredReading::Nothing() : AuthoredReading{ .Value = &Values[input] };
    }

    std::vector<AuthoredValue> Values;
};

constexpr std::uint16_t kUnknownInput = 100;

struct LevelAnswer
{
    AuthoredQueryStatus Status = AuthoredQueryStatus::Value;

    static AuthoredQueryStatus Evaluate(const LevelAnswer& self, std::span<const AuthoredValue> arguments,
                                        AuthoredValue& result)
    {
        EntityId of;
        if (!arguments[0].TryGetEntity(of))
            return AuthoredQueryStatus::Unavailable;
        result = AuthoredValue::Record({ AuthoredValue::Int(7), AuthoredValue::Bool(true) });
        return self.Status;
    }
};

CompiledAuthoredValue Constant(AuthoredValue value)
{
    CompiledAuthoredValue compiled;
    compiled.Constant = std::move(value);
    return compiled;
}

class Evaluating : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Entities.RegisterComponent<WorldTransform>();
        Entities.RegisterComponent<GameplayTagContainer>();
        Index = &Entities.AddResource<PersistentEntityIndex>();
        AuthoredQueryRegistrationScope scope(Declared, "test");
        AuthoredQueryDefinition level;
        level.Name = "test.level";
        level.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "of", "Of"));
        level.Result = AuthoredRecordRoot();
        level.Result.Children = { MakeDataField(DataFieldKind::Int, "level", "Level"),
                                  MakeDataField(DataFieldKind::Bool, "ready", "Ready") };
        (void)scope.Declare(std::move(level));
        ASSERT_TRUE(scope.Commit());
        Queries.emplace(Declared);
        Token = Queries->Bind<&LevelAnswer::Evaluate>(Declared.Find("test.level"), Level);
        Here = Entities.CreateEntity();
    }

    [[nodiscard]] AuthoredReadContext Context() const
    {
        return { .Entities = Entities, .Queries = &*Queries, .Tags = &Tags, .Inputs = Inputs };
    }

    std::uint16_t Offer(AuthoredValue value)
    {
        Inputs.Values.push_back(std::move(value));
        return static_cast<std::uint16_t>(Inputs.Values.size() - 1);
    }

    [[nodiscard]] CompiledAuthoredValue LevelOf(CompiledAuthoredValue of, std::int32_t member) const
    {
        CompiledAuthoredValue asked;
        asked.Source = AuthoredValueSource::Query;
        asked.Query = Declared.Resolve("test.level");
        asked.Arguments = { std::move(of) };
        asked.Member = member;
        return asked;
    }

    std::uint16_t Compared(CompiledAuthoredValue subject, AuthoredCompare compare, CompiledAuthoredValue with)
    {
        CompiledAuthoredCondition condition;
        condition.Subject = std::move(subject);
        condition.Comparisons = { { compare, std::move(with) } };
        return Add(std::move(condition));
    }

    std::uint16_t Group(AuthoredConditionKind kind, std::vector<std::uint16_t> children)
    {
        CompiledAuthoredCondition condition;
        condition.Kind = kind;
        condition.Children = std::move(children);
        return Add(std::move(condition));
    }

    std::uint16_t Add(CompiledAuthoredCondition condition)
    {
        Table.push_back(std::move(condition));
        return static_cast<std::uint16_t>(Table.size() - 1);
    }

    [[nodiscard]] ConditionAnswer Answer(std::uint16_t condition) { return Evaluator.Answer(Table, condition, Context()); }

    // A condition that gives each answer.
    std::uint16_t Giving(ConditionAnswer answer)
    {
        if (answer == ConditionAnswer::NotKnown)
            return Compared(CompiledInputValue(kUnknownInput), AuthoredCompare::Equals, Constant(AuthoredValue::Int(1)));
        return Compared(CompiledInputValue(Offer(AuthoredValue::Bool(answer == ConditionAnswer::Yes))),
                        AuthoredCompare::Equals, Constant(AuthoredValue::Bool(true)));
    }

    World Entities;
    PersistentEntityIndex* Index = nullptr;
    GameplayTagRegistry Tags;
    AuthoredQueryRegistry Declared;
    std::optional<AuthoredQueryDispatcher> Queries;
    LevelAnswer Level;
    AuthoredQueryBindingToken Token;
    ListedInputs Inputs;
    EntityId Here;
    std::vector<CompiledAuthoredCondition> Table;
    AuthoredEvaluator Evaluator;
};

constexpr ConditionAnswer kNo = ConditionAnswer::No;
constexpr ConditionAnswer kYes = ConditionAnswer::Yes;
constexpr ConditionAnswer kNotKnown = ConditionAnswer::NotKnown;
} // namespace

TEST_F(Evaluating, WhatIsNotKnownPassesThroughEveryGroupUnlessAnotherConditionSettlesIt)
{
    struct Row
    {
        ConditionAnswer First;
        ConditionAnswer Second;
        ConditionAnswer All;
        ConditionAnswer Any;
    };
    constexpr Row kRows[] = {
        { kYes, kYes, kYes, kYes },           { kYes, kNo, kNo, kYes },
        { kNo, kNo, kNo, kNo },               { kYes, kNotKnown, kNotKnown, kYes },
        { kNotKnown, kYes, kNotKnown, kYes }, { kNo, kNotKnown, kNo, kNotKnown },
        { kNotKnown, kNo, kNo, kNotKnown },   { kNotKnown, kNotKnown, kNotKnown, kNotKnown },
    };
    for (const Row& row : kRows)
    {
        SCOPED_TRACE(testing::Message() << static_cast<int>(row.First) << " with " << static_cast<int>(row.Second));
        const std::vector<std::uint16_t> children{ Giving(row.First), Giving(row.Second) };
        EXPECT_EQ(Answer(Group(AuthoredConditionKind::All, children)), row.All);
        EXPECT_EQ(Answer(Group(AuthoredConditionKind::Any, children)), row.Any);
    }
    EXPECT_EQ(Answer(Group(AuthoredConditionKind::Not, { Giving(kYes) })), kNo);
    EXPECT_EQ(Answer(Group(AuthoredConditionKind::Not, { Giving(kNo) })), kYes);
    EXPECT_EQ(Answer(Group(AuthoredConditionKind::Not, { Giving(kNotKnown) })), kNotKnown);
}

TEST_F(Evaluating, AnUnresolvedConditionPassesNeitherItselfNorItsOpposite)
{
    CompiledAuthoredCondition unresolved;
    unresolved.Resolved = false;
    const std::uint16_t condition = Add(std::move(unresolved));

    EXPECT_EQ(Answer(condition), kNotKnown);
    EXPECT_EQ(Answer(Group(AuthoredConditionKind::Not, { condition })), kNotKnown);
    EXPECT_EQ(Answer(static_cast<std::uint16_t>(Table.size())), kNotKnown);
}

TEST_F(Evaluating, TheFirstConditionThatDoesNotPassIsTheOneNamed)
{
    const std::uint16_t yes = Giving(kYes);
    const std::uint16_t notKnown = Giving(kNotKnown);
    const std::uint16_t no = Giving(kNo);

    EXPECT_EQ(Evaluator.FirstUnmet(Table, std::array{ yes, yes }, Context()), std::nullopt);
    EXPECT_EQ(Evaluator.FirstUnmet(Table, std::array{ yes, notKnown, no }, Context()), notKnown);
}

TEST(AuthoredComparison, NumbersOrderAcrossKindsAndEverythingElseIsOnlyEqualOrNot)
{
    using enum AuthoredCompare;
    struct Row
    {
        AuthoredValue Left;
        AuthoredCompare Compare;
        AuthoredValue Right;
        bool Holds;
    };
    const Row rows[] = {
        { AuthoredValue::Int(3), AtLeast, AuthoredValue::Float(3.0), true },
        { AuthoredValue::Int(3), Above, AuthoredValue::Float(3.0), false },
        { AuthoredValue::Float(2.5), Below, AuthoredValue::Int(3), true },
        { AuthoredValue::Float(3.5), AtMost, AuthoredValue::Int(3), false },
        { AuthoredValue::Int(3), Equals, AuthoredValue::Float(3.0), true },
        { AuthoredValue::Bool(true), NotEquals, AuthoredValue::Bool(true), false },
        { AuthoredValue::Enum("open"), Equals, AuthoredValue::Enum("open"), true },
        { AuthoredValue::Enum("open"), NotEquals, AuthoredValue::Enum("shut"), true },
        { AuthoredValue::Enum("open"), AtLeast, AuthoredValue::Enum("open"), false },
        { AuthoredValue::String("a"), NotEquals, AuthoredValue::String("b"), true },
        { AuthoredValue::Enum("open"), Equals, AuthoredValue::String("open"), false },
        { AuthoredValue::Enum("open"), NotEquals, AuthoredValue::String("shut"), false },
    };
    for (std::size_t i = 0; i < std::size(rows); ++i)
        EXPECT_EQ(AuthoredComparisonHolds(rows[i].Left, rows[i].Compare, rows[i].Right), rows[i].Holds) << "row " << i;
}

TEST(AuthoredComparison, AComparisonThatCouldNeverHoldSaysWhy)
{
    const auto refused = [](DataFieldKind left, AuthoredCompare compare, DataFieldKind right) {
        return !AuthoredComparisonRefusal(MakeDataField(left, "a", "A"), compare, MakeDataField(right, "b", "B")).empty();
    };
    EXPECT_FALSE(refused(DataFieldKind::Int, AuthoredCompare::Above, DataFieldKind::Float));
    EXPECT_FALSE(refused(DataFieldKind::Enum, AuthoredCompare::Equals, DataFieldKind::Enum));
    EXPECT_TRUE(refused(DataFieldKind::Enum, AuthoredCompare::Above, DataFieldKind::Enum));
    EXPECT_TRUE(refused(DataFieldKind::Bool, AuthoredCompare::AtLeast, DataFieldKind::Bool));
    EXPECT_TRUE(refused(DataFieldKind::Entity, AuthoredCompare::Equals, DataFieldKind::GameplayTag));
    EXPECT_TRUE(refused(DataFieldKind::Vector, AuthoredCompare::Equals, DataFieldKind::Vector));
}

TEST_F(Evaluating, AQueryThatHasNoAnswerIsANoAndOneNotYetKnownIsNot)
{
    const CompiledAuthoredValue level = LevelOf(CompiledInputValue(Offer(AuthoredValue::Entity(Here))), 0);
    const std::uint16_t atLeastFive = Compared(level, AuthoredCompare::AtLeast, Constant(AuthoredValue::Float(5.0)));
    const std::uint16_t opposite = Group(AuthoredConditionKind::Not, { atLeastFive });
    EXPECT_EQ(Answer(atLeastFive), kYes);

    Level.Status = AuthoredQueryStatus::Unavailable;
    EXPECT_EQ(Answer(atLeastFive), kNo);
    EXPECT_EQ(Answer(opposite), kYes);

    for (const AuthoredQueryStatus status : { AuthoredQueryStatus::NotYetKnown, AuthoredQueryStatus::InvalidArguments,
                                              AuthoredQueryStatus::Unbound, AuthoredQueryStatus::Stale,
                                              AuthoredQueryStatus::InvalidResult })
    {
        SCOPED_TRACE(AuthoredQueryStatusName(status));
        Level.Status = status;
        EXPECT_EQ(Answer(atLeastFive), kNotKnown);
        EXPECT_EQ(Answer(opposite), kNotKnown);
    }
}

TEST_F(Evaluating, AQueryAskedOfWhatIsNotKnownIsNotKnownEither)
{
    const std::uint16_t asked = Compared(LevelOf(CompiledInputValue(kUnknownInput), 0), AuthoredCompare::Above,
                                         Constant(AuthoredValue::Float(0.0)));
    EXPECT_EQ(Answer(asked), kNotKnown);
}

TEST_F(Evaluating, APlacedEntityIsWhicheverCarriesItsIdentityNow)
{
    const PersistentEntityId identity{ 42 };
    const CompiledAuthoredValue placed = Constant(AuthoredValue::PersistentEntity(identity));
    const CompiledAuthoredValue here = CompiledInputValue(Offer(AuthoredValue::Entity(Here)));
    const std::uint16_t isPlaced = Compared(here, AuthoredCompare::Equals, placed);
    const std::uint16_t isAnother = Compared(here, AuthoredCompare::NotEquals, placed);
    const std::uint16_t asked = Compared(LevelOf(placed, 0), AuthoredCompare::Above, Constant(AuthoredValue::Float(0.0)));

    EXPECT_EQ(Answer(isPlaced), kNo);
    EXPECT_EQ(Answer(isAnother), kYes) << "one that is not loaded is not the one that is here";
    EXPECT_EQ(Answer(asked), kNotKnown) << "nothing can be asked of it until it is loaded";

    ASSERT_TRUE(Index->Register(identity, Here, StoragePartitionId::Default()));
    EXPECT_EQ(Answer(isPlaced), kYes);
    EXPECT_EQ(Answer(isAnother), kNo);
    EXPECT_EQ(Answer(asked), kYes);
}

TEST_F(Evaluating, OnlyAnEntityThatEndedOrWasNeverGivenIsGone)
{
    const PersistentEntityId identity{ 42 };
    const auto gone = [&](CompiledAuthoredValue subject) {
        CompiledAuthoredCondition condition;
        condition.Kind = AuthoredConditionKind::Gone;
        condition.Subject = std::move(subject);
        return Add(std::move(condition));
    };
    const std::uint16_t placed = gone(Constant(AuthoredValue::PersistentEntity(identity)));
    const std::uint16_t notGone = Group(AuthoredConditionKind::Not, { placed });
    EXPECT_EQ(Answer(placed), kNo) << "its zone is not loaded";
    EXPECT_EQ(Answer(notGone), kYes);

    ASSERT_TRUE(Index->Register(identity, Here, StoragePartitionId::Default()));
    EXPECT_EQ(Answer(placed), kNo);
    Index->Unregister(identity, Here, StoragePartitionId::Default());
    EXPECT_EQ(Answer(placed), kYes);
    EXPECT_EQ(Answer(notGone), kNo);

    const EntityId dead = Entities.CreateEntity();
    const std::uint16_t byHandle = gone(CompiledInputValue(Offer(AuthoredValue::Entity(dead))));
    EXPECT_EQ(Answer(byHandle), kNo);
    Entities.DestroyEntity(dead);
    EXPECT_EQ(Answer(byHandle), kYes);
    EXPECT_EQ(Answer(gone(CompiledInputValue(Offer(AuthoredValue{})))), kYes) << "never given";
    EXPECT_EQ(Answer(gone(CompiledInputValue(kUnknownInput))), kNotKnown);
}

TEST_F(Evaluating, AQuestionAboutAnEntityThatEndedIsNotKnownWhicheverWayItIsPut)
{
    const PersistentEntityId identity{ 42 };
    Index->NoteEnded(identity);
    const CompiledAuthoredValue ended = Constant(AuthoredValue::PersistentEntity(identity));
    const CompiledAuthoredValue seven = Constant(AuthoredValue::Int(7));
    EXPECT_EQ(Answer(Compared(LevelOf(ended, 0), AuthoredCompare::Equals, seven)), kNotKnown);
    EXPECT_EQ(Answer(Compared(CompiledInputValue(Offer(AuthoredValue::Int(7))), AuthoredCompare::NotEquals,
                              LevelOf(ended, 0))),
              kNotKnown)
        << "its level is not an entity that is elsewhere";
}

TEST_F(Evaluating, WhatIsReadToKeepStillNamesAnEntityThatIsNotHere)
{
    const PersistentEntityId here{ 42 };
    const PersistentEntityId away{ 43 };
    ASSERT_TRUE(Index->Register(here, Here, StoragePartitionId::Default()));
    const CompiledAuthoredValue both = CompiledInputValue(Offer(AuthoredValue::Array(
        { AuthoredValue::PersistentEntity(here), AuthoredValue::PersistentEntity(away) })));
    const CompiledAuthoredValue one = Constant(AuthoredValue::PersistentEntity(away));

    AuthoredValue read;
    ASSERT_TRUE(Evaluator.Read(both, Context(), read));
    EXPECT_EQ(read, AuthoredValue::Array({ AuthoredValue::Entity(Here) })) << "a list holds those that are here";
    EXPECT_FALSE(Evaluator.Read(one, Context(), read));

    ASSERT_NE(Evaluator.ReadToKeep(both, Context(), read).Value, nullptr);
    EXPECT_EQ(read.Children().size(), 2u);
    ASSERT_NE(Evaluator.ReadToKeep(one, Context(), read).Value, nullptr);
    EXPECT_EQ(read, AuthoredValue::PersistentEntity(away));
    ASSERT_NE(Evaluator.ReadToKeep(Constant(AuthoredValue::Int(3)), Context(), read).Value, nullptr);
    EXPECT_EQ(read, AuthoredValue::Int(3));
}

TEST_F(Evaluating, AValueIsAMemberTurnedByAFrameAndScaled)
{
    AuthoredValue read;
    ASSERT_TRUE(Evaluator.Read(LevelOf(CompiledInputValue(Offer(AuthoredValue::Entity(Here))), 1), Context(), read));
    EXPECT_EQ(read, AuthoredValue::Bool(true));
    EXPECT_FALSE(Evaluator.Read(LevelOf(CompiledInputValue(0), 9), Context(), read)) << "no such member";
    EXPECT_TRUE(read.IsNone()) << "part of what was read was left behind";

    WorldTransform turned;
    turned.Value.Rotation = Quatf::FromAxisAngle(Vec3d(0.0f, 1.0f, 0.0f), std::numbers::pi_v<float> / 2.0f);
    Entities.AddComponent<WorldTransform>(Here, turned);
    CompiledAuthoredValue ahead = Constant(AuthoredValue::Vector({ { 0.0, 0.0, -1.0 }, 3 }));
    ahead.Frame = 0;
    ahead.Scale = 4.0f;
    ASSERT_TRUE(Evaluator.Read(ahead, Context(), read));
    AuthoredVectorValue vector;
    ASSERT_TRUE(read.TryGetVector(vector));
    const Vec3d expected = turned.Value.Rotation.RotateVector(Vec3d(0.0f, 0.0f, -1.0f)) * 4.0f;
    EXPECT_NEAR(vector.Components[0], expected.X, 1e-4);
    EXPECT_NEAR(vector.Components[2], expected.Z, 1e-4);

    ahead.Frame = Offer(AuthoredValue::Entity(Entities.CreateEntity()));
    EXPECT_FALSE(Evaluator.Read(ahead, Context(), read)) << "a frame that stands nowhere turns nothing";

    const CompiledAuthoredValue level = Constant(AuthoredValue::Vector({ { 1.0, 0.0, 0.0 }, 3 }));
    EXPECT_EQ(Answer(Compared(ahead, AuthoredCompare::Equals, level)), kNo);
    ahead.Frame = kUnknownInput;
    EXPECT_EQ(Answer(Compared(ahead, AuthoredCompare::Equals, level)), kNotKnown);
}

TEST_F(Evaluating, ATagTheEntityMustCarryIsAskedOnlyOnceItIsKnown)
{
    const GameplayTagId red = *Tags.RegisterTag("team.red");
    const GameplayTagId blue = *Tags.RegisterTag("team.blue");
    GameplayTagContainer held;
    held.Grant(red);
    Entities.AddComponent<GameplayTagContainer>(Here, held);

    const auto entityWith = [&](std::vector<CompiledAuthoredValue> carries, std::vector<CompiledAuthoredValue> lacks) {
        CompiledAuthoredCondition condition;
        condition.Kind = AuthoredConditionKind::Entity;
        condition.Subject = Constant(AuthoredValue::Entity(Here));
        condition.Carries = std::move(carries);
        condition.Lacks = std::move(lacks);
        return Answer(Add(std::move(condition)));
    };
    const CompiledAuthoredValue isRed = Constant(AuthoredValue::Tag(red));
    const CompiledAuthoredValue isBlue = Constant(AuthoredValue::Tag(blue));
    const CompiledAuthoredValue unset = Constant(AuthoredValue::Tag(GameplayTagId{}));
    const CompiledAuthoredValue unknown = CompiledInputValue(kUnknownInput);

    EXPECT_EQ(entityWith({ isRed }, { isBlue }), kYes);
    EXPECT_EQ(entityWith({ isBlue }, {}), kNo);
    EXPECT_EQ(entityWith({}, { isRed }), kNo);
    EXPECT_EQ(entityWith({ unset }, { unset }), kYes) << "one that names no tag asks nothing";
    EXPECT_EQ(entityWith({ unknown, isRed }, {}), kNotKnown);
    EXPECT_EQ(entityWith({ unknown, isBlue }, {}), kNo) << "another that fails settles it";
    EXPECT_EQ(entityWith({ unknown }, { isRed }), kNo);
}

TEST_F(Evaluating, AReadIntoItsOwnSourceKeepsTheMember)
{
    AuthoredValue read;
    const CompiledAuthoredValue level = LevelOf(CompiledInputValue(Offer(AuthoredValue::Entity(Here))), 0);
    for (int again = 0; again < 2; ++again)
    {
        ASSERT_TRUE(Evaluator.Read(level, Context(), read));
        EXPECT_EQ(read, AuthoredValue::Int(7));
    }
}
