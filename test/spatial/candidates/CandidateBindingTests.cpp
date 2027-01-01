// `candidates.evaluation` assets through the real staged data path, rebinding
// when what they were bound against moves, and the authored-query measure.

#include "CandidateHarness.h"

#include <core/assets/LooseFile.h>
#include <assets/data/DataAssetCache.h>
#include <assets/data/DataAssetLoader.h>
#include <assets/data/DataAssetTypeRegistry.h>
#include <authored/AuthoredQueryDispatcher.h>
#include <core/assets/AssetContent.h>
#include <core/logging/LoggingProvider.h>
#include <spatial/candidates/CandidateEvaluationData.h>

#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>

namespace
{
    const ZoneId kRoom{ 1 };

    class CandidateAssetTest : public ::testing::Test
    {
    protected:
        CandidateAssetTest()
            : Loader(Logging, &Types, &Schemas, &Cache)
        {
            RegisterCandidateEvaluationData(Types, Schemas, Harness.Catalogs);
            static int counter = 0;
            File = std::filesystem::temp_directory_path()
                / ("sencha_candidate_evaluation_" + std::to_string(++counter) + ".sdata");
        }

        ~CandidateAssetTest() override
        {
            UnregisterCandidateEvaluationData(Types, Schemas);
            std::error_code ec;
            std::filesystem::remove(File, ec);
        }

        [[nodiscard]] AssetStaging Stage(std::string_view data)
        {
            std::ofstream(File, std::ios::trunc) << R"({"type":"candidates.evaluation","version":1,"data":)" << data << "}";
            const AssetRecord record{ .Type = AssetType::Data,
                                      .SourceKind = AssetSourceKind::File,
                                      .Path = "asset://data/test/evaluation.sdata",
                                      .Content = LooseFile(File.generic_string()) };
            return Loader.LoadStaged(record, AssetCatalog{});
        }

        [[nodiscard]] CandidateBindEnvironment Environment() { return { &Harness.Tags, nullptr }; }

        CandidateHarness Harness;
        LoggingProvider Logging;
        DataAssetTypeRegistry Types;
        DataSchemaRegistry Schemas;
        DataAssetCache Cache;
        DataAssetLoader Loader;
        std::filesystem::path File;
    };

    constexpr std::string_view kNear = R"({ "slots": [{ "name": "spots" }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "spots" } }],
        "criteria": [{ "measure": "candidates.measure.distance", "arguments": { "slot": "querier" }, "require": { "max": 3 } }],
        "selection": { "mode": "all_qualified" } })";
    constexpr std::string_view kFar = R"({ "slots": [{ "name": "spots" }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "spots" } }],
        "criteria": [{ "measure": "candidates.measure.distance", "arguments": { "slot": "querier" }, "require": { "min": 3 } }],
        "selection": { "mode": "all_qualified" } })";
}

TEST_F(CandidateAssetTest, CompileProblemsFailTheLoadStage)
{
    const AssetStaging staged = Stage(R"({ "generators": [{ "generator": "candidates.generator.nowhere" }] })");
    EXPECT_FALSE(staged.IsValid());
    EXPECT_NE(staged.Error.find("not a generator this host offers"), std::string::npos) << staged.Error;
}

TEST_F(CandidateAssetTest, ABindingFollowsReloadsOfItsAsset)
{
    Harness.AttachBareZone(kRoom);
    ASSERT_TRUE(Loader.CommitTyped(Stage(kNear)).IsValid());
    const DataAssetHandle handle = Cache.Find("asset://data/test/evaluation.sdata");
    ASSERT_TRUE(handle.IsValid());

    CandidateEvaluationBinding binding;
    std::vector<std::string> errors;
    ASSERT_TRUE(binding.BindFrom(Cache, handle, Harness.Catalogs, Environment(), errors))
        << CandidateHarness::Joined(errors);

    const std::array spots{ CandidatePoint{ .Position = Vec3d(1, 0, 0) }, CandidatePoint{ .Position = Vec3d(8, 0, 0) } };
    const std::array slots{ CandidateSlotBinding{ 1, spots } };
    CandidateContext context = QuerierAt(Harness, kRoom, Vec3d::Zero());
    context.Slots = slots;

    ASSERT_EQ(Harness.Run(*binding.Evaluation(), context).Status, CandidateRunStatus::Success);
    ASSERT_EQ(Harness.Returned().size(), 1u);
    EXPECT_EQ(Harness.Returned()[0].Order, 0u);
    EXPECT_FALSE(binding.Refresh(Cache, Harness.Catalogs, Environment(), errors));

    // The reload replaces the description in its slot; the binding sees the
    // version move and rebinds before its next run, on the same thread.
    ASSERT_TRUE(Loader.CommitReload(Stage(kFar)));
    EXPECT_TRUE(binding.Refresh(Cache, Harness.Catalogs, Environment(), errors));
    ASSERT_NE(binding.Evaluation(), nullptr);
    ASSERT_EQ(Harness.Run(*binding.Evaluation(), context).Status, CandidateRunStatus::Success);
    ASSERT_EQ(Harness.Returned().size(), 1u);
    EXPECT_EQ(Harness.Returned()[0].Order, 1u);

    // New tags can make an unknown name resolve, so tag growth rebinds too.
    EXPECT_FALSE(binding.Refresh(Cache, Harness.Catalogs, Environment(), errors));
    (void)Harness.Tags.RegisterTag("test.new");
    EXPECT_TRUE(binding.Refresh(Cache, Harness.Catalogs, Environment(), errors));
}

TEST_F(CandidateAssetTest, ABindingGivesParametersItsOwnValuesAndKeepsThemThroughAReload)
{
    const auto within = [](double fallback) {
        return std::format(R"({{ "parameters": [ {{ "key": "far", "default": {} }} ],
            "generators": [ {{ "generator": "candidates.generator.ring", "arguments": {{ "outer_radius": 1 }} }} ],
            "criteria": [ {{ "measure": "candidates.measure.distance", "arguments": {{ "slot": "querier" }},
                             "require": {{ "max": {{ "param": "far" }} }} }} ] }})", fallback);
    };
    ASSERT_TRUE(Loader.CommitTyped(Stage(within(3))).IsValid());
    const DataAssetHandle handle = Cache.Find("asset://data/test/evaluation.sdata");
    const auto most = [](const CandidateEvaluationBinding& binding) {
        return binding.Evaluation() != nullptr ? binding.Evaluation()->Criteria()[0].Criterion.Rule.Bounds.Max : -1.0;
    };

    std::vector<std::string> errors;
    CandidateEvaluationBinding plain;
    CandidateEvaluationBinding given({ { .Key = "far", .Value = 20.0 } });
    CandidateEvaluationBinding misspelled({ { .Key = "fra", .Value = 20.0 } });
    ASSERT_TRUE(plain.BindFrom(Cache, handle, Harness.Catalogs, Environment(), errors)) << CandidateHarness::Joined(errors);
    ASSERT_TRUE(given.BindFrom(Cache, handle, Harness.Catalogs, Environment(), errors)) << CandidateHarness::Joined(errors);
    EXPECT_EQ(most(plain), 3.0);
    EXPECT_EQ(most(given), 20.0);
    EXPECT_FALSE(misspelled.BindFrom(Cache, handle, Harness.Catalogs, Environment(), errors));
    EXPECT_NE(CandidateHarness::Joined(errors).find("parameter 'fra' is not declared"), std::string::npos);

    ASSERT_TRUE(Loader.CommitReload(Stage(within(7))));
    EXPECT_TRUE(plain.Refresh(Cache, Harness.Catalogs, Environment(), errors));
    EXPECT_TRUE(given.Refresh(Cache, Harness.Catalogs, Environment(), errors));
    EXPECT_EQ(most(plain), 7.0);
    EXPECT_EQ(most(given), 20.0);
}

namespace
{
    struct AmmoTable
    {
        std::map<std::uint32_t, std::int64_t> Rounds;
    };

    AuthoredQueryStatus AmmoAbove(const AmmoTable& table, std::span<const AuthoredValue> arguments, AuthoredValue& result)
    {
        EntityId entity;
        std::int64_t minimum = 0;
        if (!arguments[0].TryGetEntity(entity) || !arguments[1].TryGetInt(minimum))
            return AuthoredQueryStatus::InvalidArguments;
        const auto found = table.Rounds.find(entity.Index);
        if (found == table.Rounds.end())
            return AuthoredQueryStatus::Unavailable;
        result = AuthoredValue::Int(found->second - minimum);
        return AuthoredQueryStatus::Value;
    }

    AuthoredQueryStatus AmmoAboveAsFloat(const AmmoTable& table, std::span<const AuthoredValue> arguments,
                                         AuthoredValue& result)
    {
        const AuthoredQueryStatus status = AmmoAbove(table, arguments, result);
        std::int64_t whole = 0;
        if (status == AuthoredQueryStatus::Value && result.TryGetInt(whole))
            result = AuthoredValue::Float(static_cast<double>(whole));
        return status;
    }

    void DeclareAmmo(AuthoredQueryRegistry& registry, DataFieldKind result)
    {
        AuthoredQueryRegistrationScope scope(registry, "test");
        AuthoredQueryDefinition ammo;
        ammo.Name = "test.ammo_above";
        ammo.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "Target", "Target"));
        DataFieldSchema minimum = MakeDataField(DataFieldKind::Int, "Minimum", "Minimum");
        minimum.Required = false;
        minimum.Default = std::int64_t{ 0 };
        ammo.Arguments.Children.push_back(std::move(minimum));
        ammo.Result = MakeDataField(result, "", "Rounds");
        ASSERT_TRUE(scope.Declare(std::move(ammo)));
        ASSERT_TRUE(scope.Commit());
    }

    constexpr std::string_view kAmmoCheck = R"({
        "generators": [{ "generator": "candidates.generator.entities", "arguments": { "tags": { "all": ["pickup.ammo"] } } }],
        "criteria": [{ "measure": "candidates.measure.authored_query",
                       "arguments": { "query": "test.ammo_above", "entity_argument": "Target", "arguments": { "Minimum": 2 } },
                       "require": { "min": 1 } }],
        "selection": { "mode": "all_qualified" }
    })";
}

TEST(CandidateAuthoredQuery, AGameQueryGatesEntityCandidates)
{
    CandidateHarness harness;
    const RuntimeZoneRecord& zone = harness.AttachBareZone(kRoom);
    const EntityId full = harness.AddTagged(Vec3d(1, 0, 0), { "pickup.ammo" }, zone.Partition);
    const EntityId low = harness.AddTagged(Vec3d(2, 0, 0), { "pickup.ammo" }, zone.Partition);
    const EntityId unknown = harness.AddTagged(Vec3d(3, 0, 0), { "pickup.ammo" }, zone.Partition);
    (void)unknown;

    AuthoredQueryRegistry registry;
    DeclareAmmo(registry, DataFieldKind::Int);
    AuthoredQueryDispatcher dispatcher(registry);
    AmmoTable table{ { { full.Index, 6 }, { low.Index, 2 } } };
    const AuthoredQueryBindingToken token = dispatcher.Bind<&AmmoAbove>(registry.Find("test.ammo_above"), table);
    CandidateEvaluator evaluator(harness.Runtime, harness.Catalogs, nullptr, &dispatcher);

    const CandidateEvaluation evaluation = harness.Compile(kAmmoCheck, &registry);
    CandidateTrace trace(CandidateTraceLevel::Full, 8);
    const CandidateRunResult result = evaluator.Evaluate(evaluation, QuerierAt(harness, kRoom, Vec3d::Zero()),
                                                         harness.Scratch, harness.Results, &trace);

    ASSERT_EQ(result.Status, CandidateRunStatus::Success);
    ASSERT_EQ(harness.Returned().size(), 1u);
    EXPECT_EQ(harness.Returned()[0].Entity, full);
    EXPECT_EQ(trace.Value(1, 0).Value, 0.0f);
    EXPECT_EQ(trace.Value(2, 0).Status, CandidateMeasureStatus::NotApplicable);
}

TEST(CandidateAuthoredQuery, WhatMayScoreAQueryIsKnownWhenItBinds)
{
    CandidateHarness harness;
    (void)harness.Tags.RegisterTag("pickup.ammo");
    const auto problems = [&harness](DataFieldKind answer, std::string_view score) {
        AuthoredQueryRegistry registry;
        DeclareAmmo(registry, answer);
        std::string text(kAmmoCheck);
        const std::string_view rule = R"("require": { "min": 1 })";
        text.replace(text.find(rule), rule.size(), "\"score\": " + std::string(score));
        CandidateEvaluation evaluation;
        std::vector<std::string> errors;
        (void)BindCandidateEvaluation(harness.CompileDesc(text), harness.Catalogs, { &harness.Tags, &registry },
                                      evaluation, errors);
        return errors;
    };
    constexpr std::string_view kCurve = R"({ "curve": { "shape": "linear", "low": 0, "high": 6 } })";
    EXPECT_TRUE(problems(DataFieldKind::Int, kCurve).empty());
    EXPECT_TRUE(problems(DataFieldKind::Bool, R"({ "expect": true })").empty());
    EXPECT_TRUE(Mentions(problems(DataFieldKind::Bool, kCurve), "is a yes or no"));
    EXPECT_TRUE(Mentions(problems(DataFieldKind::Int, R"({ "expect": true })"), "has no 'expect'"));
    EXPECT_TRUE(Mentions(problems(DataFieldKind::Int, R"({ "expect": true, "weight": 0 })"), "has no 'expect'"))
        << "one that weighs nothing is checked too";
}

TEST(CandidateAuthoredQuery, AScoreThatFitsNoAnswerIsRefusedBeforeItBinds)
{
    CandidateHarness harness;
    std::string text(kAmmoCheck);
    const std::string_view rule = R"("require": { "min": 1 })";
    text.replace(text.find(rule), rule.size(), R"("score": {})");
    EXPECT_TRUE(Mentions(harness.CompileErrors(text), "either a curve or 'expect'"));
}

TEST(CandidateAuthoredQuery, OneThatWeighsNothingIsLeftOutOnceBound)
{
    CandidateHarness harness;
    (void)harness.Tags.RegisterTag("pickup.ammo");
    AuthoredQueryRegistry registry;
    DeclareAmmo(registry, DataFieldKind::Bool);
    std::string text(kAmmoCheck);
    const std::string_view rule = R"("require": { "min": 1 })";
    text.replace(text.find(rule), rule.size(), R"("score": { "expect": true, "weight": 0 })");
    EXPECT_TRUE(harness.Compile(text, &registry).Criteria().empty());
}

TEST(CandidateAuthoredQuery, AChangedQueryContractMakesTheEvaluationStaleUntilRebound)
{
    CandidateHarness harness;
    const RuntimeZoneRecord& zone = harness.AttachBareZone(kRoom);
    const EntityId full = harness.AddTagged(Vec3d(1, 0, 0), { "pickup.ammo" }, zone.Partition);

    AuthoredQueryRegistry registry;
    DeclareAmmo(registry, DataFieldKind::Int);
    AuthoredQueryDispatcher dispatcher(registry);
    AmmoTable table{ { { full.Index, 6 } } };
    AuthoredQueryBindingToken token = dispatcher.Bind<&AmmoAbove>(registry.Find("test.ammo_above"), table);
    CandidateEvaluator evaluator(harness.Runtime, harness.Catalogs, nullptr, &dispatcher);
    const CandidateEvaluation evaluation = harness.Compile(kAmmoCheck, &registry);
    const CandidateContext context = QuerierAt(harness, kRoom, Vec3d::Zero());

    registry.RetireProvider("test");
    DeclareAmmo(registry, DataFieldKind::Float);
    EXPECT_EQ(evaluator.Evaluate(evaluation, context, harness.Scratch, harness.Results).Status,
              CandidateRunStatus::DefinitionStale);

    token = dispatcher.Bind<&AmmoAboveAsFloat>(registry.Find("test.ammo_above"), table);
    const CandidateEvaluation rebound = harness.Compile(kAmmoCheck, &registry);
    ASSERT_EQ(evaluator.Evaluate(rebound, context, harness.Scratch, harness.Results).Status,
              CandidateRunStatus::Success);
    EXPECT_EQ(harness.Returned()[0].Entity, full);
}

namespace
{
    constexpr std::string_view kSpotsFromAQuery = R"({
        "slots": [{ "name": "spots", "query": "test.spots" }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "spots" } }],
        "selection": { "mode": "all_qualified" } })";

    struct Spots
    {
        AuthoredValue Answer;
        AuthoredQueryStatus Status = AuthoredQueryStatus::Value;
        mutable EntityId AskedFor;
    };

    AuthoredQueryStatus ReadSpots(const Spots& spots, std::span<const AuthoredValue> arguments, AuthoredValue& result)
    {
        (void)arguments[0].TryGetEntity(spots.AskedFor);
        result = spots.Answer;
        return spots.Status;
    }

    template<typename T>
    void DeclareSpots(AuthoredQueryRegistry& registry)
    {
        AuthoredQueryRegistrationScope scope(registry, "test");
        AuthoredQueryDefinition spots;
        spots.Name = "test.spots";
        spots.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "agent", "Agent"));
        AuthoredValueTraits<T>::Describe(spots.Result);
        ASSERT_TRUE(scope.Declare(std::move(spots)));
        ASSERT_TRUE(scope.Commit());
    }

    // Where a run finds places when the slot's query answers with `answer`.
    template<typename T>
    std::vector<Vec3d> PlacesFrom(CandidateHarness& harness, const T& answer, EntityId querier = {})
    {
        AuthoredQueryRegistry registry;
        DeclareSpots<T>(registry);
        AuthoredQueryDispatcher dispatcher(registry);
        const Spots spots{ .Answer = AuthoredValueTraits<T>::Encode(answer), .AskedFor = {} };
        const AuthoredQueryBindingToken token = dispatcher.Bind<&ReadSpots>(registry.Find("test.spots"), spots);
        CandidateEvaluator evaluator(harness.Runtime, harness.Catalogs, nullptr, &dispatcher);
        CandidateContext context = QuerierAt(harness, kRoom, Vec3d::Zero());
        context.Querier = querier;
        (void)evaluator.Evaluate(harness.Compile(kSpotsFromAQuery, &registry), context, harness.Scratch, harness.Results);
        EXPECT_EQ(spots.AskedFor, querier);
        std::vector<Vec3d> places;
        for (const CandidateResultEntry& entry : harness.Returned())
            places.push_back(entry.Position);
        return places;
    }
}

TEST(CandidateSlotQuery, ASlotHoldsWhatItsQueryAnswersTheQuerierWith)
{
    CandidateHarness harness;
    harness.AttachBareZone(kRoom);
    const EntityId querier = harness.AddPlaced(Vec3d::Zero());
    const EntityId friendly = harness.AddPlaced(Vec3d(4, 0, 0));
    const Vec3d a(1, 0, 0);
    const Vec3d b(2, 0, 0);
    EXPECT_EQ(PlacesFrom(harness, a, querier), std::vector{ a });
    EXPECT_EQ(PlacesFrom(harness, std::vector{ a, b }, querier), (std::vector{ a, b }));
    EXPECT_EQ(PlacesFrom(harness, friendly, querier), std::vector{ Vec3d(4, 0, 0) });
    EXPECT_EQ(PlacesFrom(harness, CandidatePoint{ .Position = b }, querier), std::vector{ b });
    EXPECT_EQ(PlacesFrom(harness, std::vector{ CandidatePoint{ .Position = b }, CandidatePoint{ .Entity = friendly } }, querier),
              (std::vector{ b, Vec3d(4, 0, 0) }));
    EXPECT_TRUE(PlacesFrom(harness, std::vector<Vec3d>{}, querier).empty());
}

TEST(CandidateSlotQuery, WhatTheCallerPutsInASlotStandsOverItsQuery)
{
    CandidateHarness harness;
    harness.AttachBareZone(kRoom);
    AuthoredQueryRegistry registry;
    DeclareSpots<Vec3d>(registry);
    AuthoredQueryDispatcher dispatcher(registry);
    const Spots spots{ .Answer = AuthoredValueTraits<Vec3d>::Encode(Vec3d(1, 0, 0)), .AskedFor = {} };
    const AuthoredQueryBindingToken token = dispatcher.Bind<&ReadSpots>(registry.Find("test.spots"), spots);
    CandidateEvaluator evaluator(harness.Runtime, harness.Catalogs, nullptr, &dispatcher);
    const std::array theCallers{ CandidatePoint{ .Position = Vec3d(9, 0, 0) } };
    const std::array slots{ CandidateSlotBinding{ 1, theCallers } };
    CandidateContext context = QuerierAt(harness, kRoom, Vec3d::Zero());
    context.Slots = slots;
    (void)evaluator.Evaluate(harness.Compile(kSpotsFromAQuery, &registry), context, harness.Scratch, harness.Results);
    ASSERT_EQ(harness.Returned().size(), 1u);
    EXPECT_FLOAT_EQ(harness.Returned()[0].Position.X, 9.0f);
}

TEST(CandidateSlotQuery, ARequiredSlotWithNoAnswerIsMissingContext)
{
    CandidateHarness harness;
    harness.AttachBareZone(kRoom);
    AuthoredQueryRegistry registry;
    DeclareSpots<Vec3d>(registry);
    AuthoredQueryDispatcher dispatcher(registry);
    const Spots nothing{ .Answer = {}, .Status = AuthoredQueryStatus::Unavailable, .AskedFor = {} };
    const AuthoredQueryBindingToken token = dispatcher.Bind<&ReadSpots>(registry.Find("test.spots"), nothing);
    CandidateEvaluator evaluator(harness.Runtime, harness.Catalogs, nullptr, &dispatcher);
    EXPECT_EQ(evaluator.Evaluate(harness.Compile(kSpotsFromAQuery, &registry), QuerierAt(harness, kRoom, Vec3d::Zero()),
                                 harness.Scratch, harness.Results)
                  .Status,
              CandidateRunStatus::ContextMissing);
}

TEST(CandidateSlotQuery, ASlotsQueryIsGivenTheTagItsArgumentNames)
{
    CandidateHarness harness;
    const GameplayTagId wanted = *harness.Tags.RegisterTag("spot.wanted");
    AuthoredQueryRegistry registry;
    AuthoredQueryRegistrationScope scope(registry, "test");
    AuthoredQueryDefinition spots;
    spots.Name = "test.spots";
    spots.Arguments.Children.push_back(MakeDataField(DataFieldKind::Entity, "agent", "Agent"));
    spots.Arguments.Children.push_back(MakeDataField(DataFieldKind::GameplayTag, "tag", "Tag"));
    AuthoredValueTraits<Vec3d>::Describe(spots.Result);
    ASSERT_TRUE(scope.Declare(std::move(spots)));
    ASSERT_TRUE(scope.Commit());
    const CandidateEvaluation evaluation = harness.Compile(R"({
        "slots": [{ "name": "spots", "query": "test.spots", "arguments": { "tag": { "tag": "spot.wanted" } } }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "spots" } }],
        "selection": { "mode": "all_qualified" } })", &registry);
    ASSERT_EQ(evaluation.SlotQueries().size(), 1u);
    GameplayTagId given;
    ASSERT_TRUE(evaluation.SlotQueries()[0].Asked.Call.Arguments.TryGetTag(1, given));
    EXPECT_EQ(given, wanted);
}

TEST(CandidateSlotQuery, AQueryThatDoesNotAnswerWithPlacesDoesNotBind)
{
    CandidateHarness harness;
    AuthoredQueryRegistry registry;
    DeclareSpots<std::string>(registry);
    const CandidateEvaluationDesc desc = harness.CompileDesc(kSpotsFromAQuery);
    CandidateEvaluation evaluation;
    std::vector<std::string> errors;
    EXPECT_FALSE(BindCandidateEvaluation(desc, harness.Catalogs, CandidateBindEnvironment{ &harness.Tags, &registry },
                                         evaluation, errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("'spots'"), std::string::npos) << errors.front();
    EXPECT_NE(errors.front().find("test.spots"), std::string::npos) << errors.front();
}
