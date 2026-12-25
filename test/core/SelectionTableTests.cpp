// A selection table compiles without a World, binds its queries and interrupt
// against one, and picks an option by weighted curves, held by commitment and
// margin, with a seeded band pick that is a pure function of its inputs.

#include <authored/AuthoredQueryDispatcher.h>
#include <core/json/JsonParser.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/selection/SelectionRun.h>
#include <logic/selection/SelectionTable.h>
#include <logic/selection/SelectionTableDesc.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace
{
    // Answers test.value(subject) from a per-entity table; Unavailable for an
    // entity it has no value for.
    struct Values
    {
        std::map<EntityId, double> Of;
        mutable int Asked = 0;

        static AuthoredQueryStatus Evaluate(const Values& self, std::span<const AuthoredValue> arguments,
                                            AuthoredValue& result)
        {
            ++self.Asked;
            EntityId subject;
            if (!arguments[0].TryGetEntity(subject))
                return AuthoredQueryStatus::InvalidArguments;
            const auto found = self.Of.find(subject);
            if (found == self.Of.end())
                return AuthoredQueryStatus::Unavailable;
            result = AuthoredValue::Float(found->second);
            return AuthoredQueryStatus::Value;
        }
    };

    AuthoredQueryDefinition Query(std::string name, DataFieldKind result)
    {
        AuthoredQueryDefinition definition;
        definition.Name = std::move(name);
        DataFieldSchema subject;
        subject.Key = "subject";
        subject.Kind = DataFieldKind::Entity;
        definition.Arguments.Children.push_back(std::move(subject));
        definition.Result.Kind = result;
        return definition;
    }

    // Answers 1 for the one tag it is given, 0 for any other.
    struct WantedTag
    {
        GameplayTagId Tag;

        static AuthoredQueryStatus Evaluate(const WantedTag& self, std::span<const AuthoredValue> arguments,
                                            AuthoredValue& result)
        {
            GameplayTagId asked;
            if (!arguments[1].TryGetTag(asked))
                return AuthoredQueryStatus::InvalidArguments;
            result = AuthoredValue::Float(asked == self.Tag ? 1.0 : 0.0);
            return AuthoredQueryStatus::Value;
        }
    };

    AuthoredQueryDefinition TagQuery(std::string name)
    {
        AuthoredQueryDefinition definition = Query(std::move(name), DataFieldKind::Float);
        definition.Arguments.Children.push_back(MakeDataField(DataFieldKind::GameplayTag, "tag", "Tag"));
        return definition;
    }

    struct SelectionHarness
    {
        World Entities;
        AuthoredQueryRegistry Registry;
        std::optional<AuthoredQueryDispatcher> Dispatcher;
        std::vector<AuthoredQueryBindingToken> Tokens;
        Values Answers;
        WantedTag Wanted;
        SelectionScratch Scratch;
        EntityId Querier;
        EntityId Threat;
        std::vector<EntityId> Others;

        SelectionHarness()
        {
            Entities.RegisterComponent<GameplayTagContainer>();
            Entities.AddResource<GameplayTagRegistry>();
            (void)Entities.GetResource<GameplayTagRegistry>().RegisterTag("state.hit");
            Wanted.Tag = Entities.GetResource<GameplayTagRegistry>().FindTag("state.hit");
            AuthoredQueryRegistrationScope scope(Registry, "test");
            (void)scope.Declare(Query("test.value", DataFieldKind::Float));
            (void)scope.Declare(Query("test.name", DataFieldKind::String));
            (void)scope.Declare(TagQuery("test.tag"));
            EXPECT_TRUE(scope.Commit());
            Dispatcher.emplace(Registry);
            Tokens.push_back(Dispatcher->Bind<&WantedTag::Evaluate>(Registry.Find("test.tag"), Wanted));
            Tokens.push_back(Dispatcher->Bind<&Values::Evaluate>(Registry.Find("test.value"), Answers));
            Querier = Entities.CreateEntity();
            Threat = Entities.CreateEntity();
        }

        static JsonValue Json(std::string_view text)
        {
            std::optional<JsonValue> parsed = JsonParse(text);
            EXPECT_TRUE(parsed.has_value()) << text;
            return parsed.value_or(JsonValue(JsonValue::Object{}));
        }

        std::optional<SelectionTable> Bind(std::string_view text, std::vector<std::string>* errorsOut = nullptr)
        {
            SelectionTableDesc desc;
            std::vector<std::string> errors;
            if (!CompileSelectionTableDesc(Json(text), desc, errors))
            {
                if (errorsOut != nullptr)
                    *errorsOut = errors;
                return std::nullopt;
            }
            SelectionTable table;
            if (!BindSelectionTable(desc, &Registry, &Entities.GetResource<GameplayTagRegistry>(), table, errors))
            {
                if (errorsOut != nullptr)
                    *errorsOut = errors;
                return std::nullopt;
            }
            return table;
        }

        SelectionResult Choose(const SelectionTable& table, std::optional<std::uint32_t> current = std::nullopt,
                               float currentSeconds = 0.0f, std::uint64_t seed = 0, SelectionTrace* trace = nullptr)
        {
            std::vector<EntityId> entities{ Querier, Threat };
            entities.insert(entities.end(), Others.begin(), Others.end());
            SelectionRun run(Entities, &*Dispatcher, table,
                             SelectionContext{ .Entities = entities,
                                               .Current = current,
                                               .CurrentSeconds = currentSeconds,
                                               .Seed = seed },
                             Scratch, trace);
            return run.Choose(WholeTable(table));
        }

        // The querier's own test.value, as a distance.
        void Distance(double metres) { Answers.Of[Querier] = metres; }
    };

    constexpr std::string_view kDistanceTable = R"({
        "name": "distance",
        "entities": ["threat"],
        "switch_margin": 0.2,
        "options": [
            { "name": "close", "commit_seconds": 1.0, "considerations": [
                { "query": "test.value", "score": { "curve": { "shape": "linear", "direction": "falling", "low": 0, "high": 10 } } } ] },
            { "name": "far", "considerations": [
                { "query": "test.value", "score": { "curve": { "shape": "linear", "low": 0, "high": 10 } } } ] }
        ]
    })";
}

TEST(SelectionTable, CompileRejectsWhatItCannotResolve)
{
    SelectionHarness harness;
    std::vector<std::string> errors;
    EXPECT_FALSE(harness.Bind(R"({ "options": [ { "name": "a", "considerations": [ { "require": { "min": 0 } } ] } ] })", &errors));
    ASSERT_FALSE(errors.empty()) << "a consideration that asks nothing";

    errors.clear();
    EXPECT_FALSE(harness.Bind(R"({ "options": [ { "name": "a" }, { "name": "a" } ] })", &errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("used twice"), std::string::npos);

    errors.clear();
    EXPECT_FALSE(harness.Bind(R"({ "entities": ["threat"], "options": [ { "name": "a", "considerations": [
        { "query": "test.value", "entities": { "subject": "nobody" }, "require": { "min": 0 } } ] } ] })", &errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("'nobody' is not an entity"), std::string::npos);
}

TEST(SelectionTable, AScoreThatWeighsNothingIsCheckedAndLeftOut)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(R"({ "options": [ { "name": "a", "considerations": [
        { "query": "test.value", "score": { "weight": 0, "curve": { "shape": "linear", "low": 0, "high": 1 } } },
        { "query": "test.value", "score": { "weight": 2, "curve": { "shape": "linear", "low": 0, "high": 1 } } } ] } ] })");
    ASSERT_TRUE(table);
    ASSERT_EQ(table->Options().front().Considerations.size(), 1u);
    EXPECT_EQ(table->Options().front().Considerations.front().Rule.Weight, 2.0f);

    std::vector<std::string> errors;
    EXPECT_FALSE(harness.Bind(R"({ "options": [ { "name": "a", "considerations": [
        { "query": "test.nothing", "score": { "weight": 0 } } ] } ] })", &errors));
    EXPECT_FALSE(errors.empty());
}

TEST(SelectionTable, AMisspelledKeyIsRefusedByPathAndAQuerysOwnArgumentsAreNot)
{
    const auto compile = [](std::string_view json) {
        SelectionTableDesc desc;
        std::vector<std::string> errors;
        (void)CompileSelectionTableDesc(SelectionHarness::Json(std::string(json)), desc, errors);
        return errors.empty() ? std::string{} : errors.front();
    };
    EXPECT_NE(compile(R"({ "swich_margin": 1, "options": [ { "name": "a" } ] })").find("$.swich_margin"), std::string::npos);
    EXPECT_NE(compile(R"({ "options": [ { "name": "a", "considerations": [
                  { "query": "test.value", "requires": { "min": 0 } } ] } ] })").find("$.options[0].considerations[0].requires"),
              std::string::npos);
    EXPECT_EQ(compile(R"({ "options": [ { "name": "a", "considerations": [
                  { "query": "test.value", "arguments": { "seconds": 2 }, "entities": { "of": "querier" }, "require": { "min": 0 } } ] } ] })"),
              "");
}

TEST(SelectionTable, BindRejectsUnknownAndUnscorableQueries)
{
    SelectionHarness harness;
    std::vector<std::string> errors;
    EXPECT_FALSE(harness.Bind(R"({ "options": [ { "name": "a", "considerations": [
        { "query": "test.nothing", "require": { "min": 0 } } ] } ] })", &errors));
    EXPECT_FALSE(errors.empty());

    errors.clear();
    EXPECT_FALSE(harness.Bind(R"({ "entities": ["threat"], "options": [ { "name": "a", "considerations": [
        { "query": "test.name", "entities": { "subject": "threat" }, "require": { "min": 0 } } ] } ] })", &errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("no curve can score"), std::string::npos);

    errors.clear();
    EXPECT_FALSE(harness.Bind(R"({ "entities": ["threat"], "options": [ { "name": "a", "considerations": [
        { "query": "test.value", "entities": { "subject": "threat" }, "score": {} } ] } ] })", &errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("needs a curve"), std::string::npos);
}

TEST(SelectionTable, AQueryIsAskedAboutTheTagItsArgumentNames)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(R"({ "options": [ { "name": "a", "considerations": [
        { "query": "test.tag", "arguments": { "tag": { "tag": "state.hit" } }, "require": { "min": 1 } } ] } ] })");
    ASSERT_TRUE(table);
    EXPECT_EQ(harness.Choose(*table).Status, SelectionStatus::Success);
}

TEST(SelectionTable, ATagArgumentThatNamesNoTagDoesNotBind)
{
    SelectionHarness harness;
    for (const auto& [argument, problem] :
         { std::pair{ R"({ "tag": "state.unheard_of" })", "'state.unheard_of' is not a tag" },
           std::pair{ R"("state.hit")", R"(is written as {"tag": ...})" },
           std::pair{ R"({ "tag": 3 })", R"(is written as {"tag": ...})" } })
    {
        std::vector<std::string> errors;
        EXPECT_FALSE(harness.Bind(std::string(R"({ "options": [ { "name": "a", "considerations": [
            { "query": "test.tag", "arguments": { "tag": )")
                                      + argument + R"( }, "require": { "min": 1 } } ] } ] })",
                                  &errors));
        ASSERT_FALSE(errors.empty()) << argument;
        EXPECT_NE(errors.front().find(problem), std::string::npos) << errors.front();
        EXPECT_NE(errors.front().find("argument 'tag'"), std::string::npos) << errors.front();
    }
}

TEST(SelectionTable, ChoosesTheBestWeightedOption)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(kDistanceTable);
    ASSERT_TRUE(table);
    harness.Distance(2.0);
    EXPECT_EQ(harness.Choose(*table).Option, 0u);
    harness.Distance(9.0);
    const SelectionResult far = harness.Choose(*table);
    EXPECT_EQ(far.Status, SelectionStatus::Success);
    EXPECT_EQ(far.Option, 1u);
    EXPECT_NEAR(far.Score, 0.9f, 1e-6f);
}

TEST(SelectionTable, ARequirementDisqualifiesAndTheTraceSaysWhich)
{
    SelectionHarness harness;
    harness.Answers.Of[harness.Threat] = 3.0;
    const std::optional<SelectionTable> table = harness.Bind(R"({
        "entities": ["threat"],
        "options": [
            { "name": "needs_five", "considerations": [
                { "query": "test.value", "entities": { "subject": "threat" }, "require": { "min": 5 } } ] },
            { "name": "fallback" }
        ]
    })");
    ASSERT_TRUE(table);
    SelectionTrace trace;
    const SelectionResult result = harness.Choose(*table, std::nullopt, 0.0f, 0, &trace);
    EXPECT_EQ(result.Option, 1u);
    ASSERT_EQ(trace.Options.size(), 2u);
    EXPECT_FALSE(trace.Options[0].Qualified);
    EXPECT_EQ(trace.Options[0].RejectedBy, 0u);
    EXPECT_FLOAT_EQ(trace.Values[trace.Options[0].FirstValue].Value, 3.0f);
    EXPECT_EQ(DescribeSelectionTrace(trace, *table, WholeTable(*table)),
              "  needs_five: disqualified by test.value = 3.000\n  fallback: score 1.000\n");

    harness.Answers.Of[harness.Threat] = 7.0;
    EXPECT_EQ(harness.Choose(*table).Option, 0u);
}

TEST(SelectionTable, UnmeasuredValuesDisqualifyUnlessScored)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> strict = harness.Bind(R"({
        "entities": ["threat"],
        "options": [ { "name": "a", "considerations": [
            { "query": "test.value", "entities": { "subject": "threat" },
              "score": { "curve": { "shape": "linear", "low": 0, "high": 10 } } } ] } ]
    })");
    ASSERT_TRUE(strict);
    EXPECT_EQ(harness.Choose(*strict).Status, SelectionStatus::NoneQualified);

    const std::optional<SelectionTable> lenient = harness.Bind(R"({
        "entities": ["threat"],
        "options": [ { "name": "a", "considerations": [
            { "query": "test.value", "entities": { "subject": "threat" }, "unmeasured": { "score": 0.25 },
              "score": { "curve": { "shape": "linear", "low": 0, "high": 10 } } } ] } ]
    })");
    ASSERT_TRUE(lenient);
    const SelectionResult result = harness.Choose(*lenient);
    EXPECT_EQ(result.Status, SelectionStatus::Success);
    EXPECT_FLOAT_EQ(result.Score, 0.25f);
}

TEST(SelectionTable, CommitmentHoldsUntilItRunsOutOrIsInterrupted)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(R"({
        "interrupt": { "any": ["state.hit"] },
        "options": [
            { "name": "close", "commit_seconds": 1.0, "considerations": [
                { "query": "test.value", "score": { "curve": { "shape": "linear", "direction": "falling", "low": 0, "high": 10 } } } ] },
            { "name": "far", "considerations": [
                { "query": "test.value", "score": { "curve": { "shape": "linear", "low": 0, "high": 10 } } } ] }
        ]
    })");
    ASSERT_TRUE(table);

    harness.Distance(9.0);
    const SelectionResult held = harness.Choose(*table, 0u, 0.5f);
    EXPECT_EQ(held.Option, 0u);
    EXPECT_EQ(held.Decision, SelectionDecision::Committed);
    EXPECT_EQ(harness.Choose(*table, 0u, 1.0f).Option, 1u);

    GameplayTagContainer tags;
    (void)tags.Grant(harness.Entities.GetResource<GameplayTagRegistry>().FindTag("state.hit"));
    harness.Entities.AddComponent<GameplayTagContainer>(harness.Querier, tags);
    const SelectionResult interrupted = harness.Choose(*table, 0u, 0.5f);
    EXPECT_TRUE(interrupted.Interrupted);
    EXPECT_EQ(interrupted.Option, 1u);
}

TEST(SelectionTable, AnotherOptionMustBeatTheCurrentByTheMargin)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(kDistanceTable);
    ASSERT_TRUE(table);
    harness.Distance(5.5);
    const SelectionResult held = harness.Choose(*table, 0u, 5.0f);
    EXPECT_EQ(held.Option, 0u);
    EXPECT_EQ(held.Decision, SelectionDecision::WithinMargin);
    harness.Distance(6.5);
    EXPECT_EQ(harness.Choose(*table, 0u, 5.0f).Option, 1u);
}

TEST(SelectionTable, BandPickIsSeededAndStaysInTheBand)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(R"({
        "entities": ["a", "b", "c", "d"],
        "selection": { "mode": "pick_from_band", "band_width": 0.1 },
        "options": [
            { "name": "a", "considerations": [ { "query": "test.value", "entities": { "subject": "a" }, "score": { "curve": { "shape": "linear", "low": 0, "high": 1 } } } ] },
            { "name": "b", "considerations": [ { "query": "test.value", "entities": { "subject": "b" }, "score": { "curve": { "shape": "linear", "low": 0, "high": 1 } } } ] },
            { "name": "c", "considerations": [ { "query": "test.value", "entities": { "subject": "c" }, "score": { "curve": { "shape": "linear", "low": 0, "high": 1 } } } ] },
            { "name": "d", "considerations": [ { "query": "test.value", "entities": { "subject": "d" }, "score": { "curve": { "shape": "linear", "low": 0, "high": 1 } } } ] }
        ]
    })");
    ASSERT_TRUE(table);
    harness.Others = { harness.Entities.CreateEntity(), harness.Entities.CreateEntity(), harness.Entities.CreateEntity() };
    harness.Answers.Of = { { harness.Threat, 0.95 }, { harness.Others[0], 0.9 }, { harness.Others[1], 0.88 },
                           { harness.Others[2], 0.5 } };
    std::set<std::uint32_t> picked;
    for (std::uint64_t seed = 0; seed < 64; ++seed)
    {
        const std::uint32_t option = harness.Choose(*table, std::nullopt, 0.0f, seed).Option;
        EXPECT_EQ(option, harness.Choose(*table, std::nullopt, 0.0f, seed).Option);
        picked.insert(option);
    }
    EXPECT_EQ(picked, (std::set<std::uint32_t>{ 0u, 1u, 2u }));
}

TEST(SelectionTable, AnOptionTheCallerRulesOutNeitherWinsNorHolds)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(kDistanceTable);
    ASSERT_TRUE(table);
    const EntityId entities[] = { harness.Querier, harness.Threat };
    harness.Distance(2.0);
    SelectionTrace trace;
    SelectionRun run(harness.Entities, &*harness.Dispatcher, *table,
                     SelectionContext{ .Entities = entities, .Current = 0u, .CurrentSeconds = 0.0f, .Unavailable = 1u },
                     harness.Scratch, &trace);
    const SelectionResult result = run.Choose(WholeTable(*table));
    EXPECT_EQ(result.Option, 1u);
    EXPECT_EQ(result.Decision, SelectionDecision::Chosen);
    EXPECT_TRUE(trace.Options[0].Unavailable);
    EXPECT_FALSE(trace.Options[0].Qualified);
}

TEST(SelectionTable, TooSmallAContextIsMissingNotAChoice)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(kDistanceTable);
    ASSERT_TRUE(table);
    harness.Distance(1.0);
    EXPECT_EQ(harness.Choose(*table, 7u).Status, SelectionStatus::ContextMissing);
    const EntityId onlyTheQuerier[] = { harness.Querier };
    SelectionRun run(harness.Entities, &*harness.Dispatcher, *table,
                     SelectionContext{ .Entities = onlyTheQuerier, .Current = std::nullopt }, harness.Scratch);
    EXPECT_EQ(run.Choose(WholeTable(*table)).Status, SelectionStatus::ContextMissing);
}

TEST(SelectionTable, AQuestionSeveralRulesReadIsAskedOnceARun)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(R"({
        "entities": ["threat"],
        "options": [
            { "name": "near", "considerations": [
                { "query": "test.value", "require": { "max": 5 } },
                { "query": "test.value", "score": { "curve": { "shape": "linear", "low": 0, "high": 10 } } } ] },
            { "name": "far", "considerations": [
                { "query": "test.value", "entities": { "subject": "querier" }, "require": { "min": 5 } } ] },
            { "name": "threatened", "considerations": [
                { "query": "test.value", "entities": { "subject": "threat" }, "require": { "min": 5 } } ] }
        ] })");
    ASSERT_TRUE(table);
    EXPECT_EQ(table->Questions().size(), 2u) << "the querier's value and the threat's";
    harness.Distance(3.0);
    harness.Answers.Of[harness.Threat] = 1.0;
    EXPECT_EQ(harness.Choose(*table).Option, 0u);
    EXPECT_EQ(harness.Answers.Asked, 2);

    harness.Distance(8.0);
    EXPECT_EQ(harness.Choose(*table).Option, 1u) << "an answer was kept from the run before";
    EXPECT_EQ(harness.Answers.Asked, 4);
}

TEST(SelectionTable, AQuestionNoRuleReachesIsNotAsked)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(R"({
        "entities": ["threat"],
        "options": [ { "name": "a", "considerations": [
            { "query": "test.value", "require": { "min": 5 } },
            { "query": "test.value", "entities": { "subject": "threat" }, "require": { "min": 5 } } ] } ] })");
    ASSERT_TRUE(table);
    harness.Distance(1.0);
    EXPECT_EQ(harness.Choose(*table).Status, SelectionStatus::NoneQualified);
    EXPECT_EQ(harness.Answers.Asked, 1) << "the first rule had already ruled the option out";
}

TEST(SelectionTable, ItsFormTitlesEachOptionByItsName)
{
    const DataSchema schema = MakeSelectionTableSchema();
    const auto options = std::ranges::find(schema.Root.Children, "options", &DataFieldSchema::Key);
    ASSERT_NE(options, schema.Root.Children.end());
    EXPECT_EQ(options->Editor.TitleKey, "name");
}

namespace
{
    // Three options that need the querier's value to be at least 1, 2 and 3; the later the better.
    constexpr std::string_view kSteps = R"({ "options": [
        { "name": "one", "considerations": [ { "query": "test.value", "require": { "min": 1 } },
            { "query": "test.value", "score": { "curve": { "shape": "linear", "low": 0, "high": 100 } } } ] },
        { "name": "two", "considerations": [ { "query": "test.value", "require": { "min": 2 } } ] },
        { "name": "three", "considerations": [ { "query": "test.value", "require": { "min": 3 } } ] } ] })";
}

TEST(SelectionTable, AGroupIsChosenFromAloneAndHoldsNothingOutsideIt)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(kSteps);
    ASSERT_TRUE(table);
    harness.Distance(2.0);
    const EntityId entities[] = { harness.Querier };
    SelectionTrace trace;
    SelectionRun run(harness.Entities, &*harness.Dispatcher, *table, SelectionContext{ .Entities = entities, .Current = 1u },
                     harness.Scratch, &trace);
    EXPECT_EQ(run.Choose({ .First = 0, .Count = 1, .SwitchMargin = 10.0f }).Option, 0u) << "it held an option of another group";
    EXPECT_FALSE(trace.Options[1].Weighed);
    EXPECT_EQ(run.Choose({ .First = 2, .Count = 1 }).Status, SelectionStatus::NoneQualified);
    EXPECT_TRUE(run.Qualifies(1));
    EXPECT_EQ(harness.Answers.Asked, 1);
}

TEST(SelectionTable, TheFirstThatQualifiesIsChosenWhateverItScores)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(kSteps);
    ASSERT_TRUE(table);
    harness.Distance(2.0);
    const EntityId entities[] = { harness.Querier };
    SelectionRun run(harness.Entities, &*harness.Dispatcher, *table, SelectionContext{ .Entities = entities, .Current = 1u },
                     harness.Scratch);
    EXPECT_EQ(run.Choose({ .First = 0, .Count = 3, .Mode = SelectionMode::First, .SwitchMargin = 10.0f }).Option, 0u);
    EXPECT_EQ(run.Choose({ .First = 0, .Count = 3, .Mode = SelectionMode::Best }).Option, 1u);
}

TEST(SelectionTable, ToldToAskAgainARunHearsWhatHasChanged)
{
    SelectionHarness harness;
    const std::optional<SelectionTable> table = harness.Bind(kSteps);
    ASSERT_TRUE(table);
    harness.Distance(1.0);
    const EntityId entities[] = { harness.Querier };
    SelectionRun run(harness.Entities, &*harness.Dispatcher, *table, SelectionContext{ .Entities = entities, .Current = std::nullopt }, harness.Scratch);
    EXPECT_FALSE(run.Qualifies(2));
    harness.Distance(3.0);
    EXPECT_FALSE(run.Qualifies(2)) << "one run saw two answers to one question";
    run.AskAgain(std::vector<std::uint32_t>{ 0 });
    EXPECT_TRUE(run.Qualifies(2));
}
