// What an evaluation leaves to whoever uses it, filled in when it compiles.

#include "CandidateHarness.h"

#include <format>
#include <string>
#include <vector>

namespace
{
    constexpr std::string_view kRing = R"({
        "parameters": [ { "key": "reach", "default": 5 }, { "key": "hidden", "default": 0 }, { "key": "nearest", "default": 1 } ],
        "generators": [ { "generator": "candidates.generator.ring",
                          "arguments": { "outer_radius": { "param": "reach" }, "points_per_ring": 4 } } ],
        "criteria": [
            { "measure": "candidates.measure.distance", "arguments": { "slot": "querier" },
              "require": { "min": { "param": "nearest" }, "max": { "param": "reach" } } },
            { "measure": "candidates.measure.distance", "arguments": { "slot": "querier" },
              "score": { "weight": { "param": "hidden" }, "curve": { "shape": "linear", "low": 0, "high": 9 } } } ] })";

    struct Compiled
    {
        bool Ok = false;
        CandidateEvaluationDesc Desc;
        std::string Errors;
    };

    Compiled Compile(std::string_view json, const std::vector<AuthoredParameterValue>& given = {})
    {
        CandidateHarness harness;
        Compiled out;
        std::vector<std::string> errors;
        out.Ok = CompileCandidateEvaluationDesc(*JsonParse(json), harness.Catalogs, out.Desc, errors, given);
        out.Errors = CandidateHarness::Joined(errors);
        return out;
    }

    void ExpectRefused(const Compiled& compiled, std::string_view why)
    {
        EXPECT_FALSE(compiled.Ok);
        EXPECT_NE(compiled.Errors.find(why), std::string::npos) << compiled.Errors;
    }
}

TEST(CandidateParameters, ACriterionReadsWhatWasGivenOrTheDefault)
{
    const Compiled plain = Compile(kRing);
    ASSERT_TRUE(plain.Ok) << plain.Errors;
    EXPECT_EQ(plain.Desc.Criteria.front().Rule.Bounds.Max, 5.0);

    const Compiled far = Compile(kRing, { { .Key = "reach", .Value = 12.0 } });
    ASSERT_TRUE(far.Ok) << far.Errors;
    EXPECT_EQ(far.Desc.Criteria.front().Rule.Bounds.Min, 1.0);
    EXPECT_EQ(far.Desc.Criteria.front().Rule.Bounds.Max, 12.0);
}

TEST(CandidateParameters, AScoreThatWeighsNothingIsLeftOut)
{
    const Compiled without = Compile(kRing);
    ASSERT_TRUE(without.Ok) << without.Errors;
    EXPECT_EQ(without.Desc.Criteria.size(), 1u);

    const Compiled with = Compile(kRing, { { .Key = "hidden", .Value = 2.0 } });
    ASSERT_TRUE(with.Ok) << with.Errors;
    ASSERT_EQ(with.Desc.Criteria.size(), 2u);
    EXPECT_EQ(with.Desc.Criteria.back().AuthoredIndex, 1u);
    EXPECT_EQ(with.Desc.Criteria.back().Rule.Weight, 2.0f);

    ExpectRefused(Compile(kRing, { { .Key = "hidden", .Value = -1.0 } }),
                  "criterion 1 'candidates.measure.distance' (set by 'hidden'): a score weight is finite and at least 0");
}

TEST(CandidateParameters, ACriterionThatWeighsNothingIsStillChecked)
{
    const auto weighingNothing = [](std::string_view rule) {
        return Compile(std::format(R"({{ "generators": [ {{ "generator": "candidates.generator.ring",
                                                           "arguments": {{ "outer_radius": 3 }} }} ],
                                         "criteria": [ {{ "measure": "candidates.measure.distance", {} }} ] }})", rule));
    };
    ExpectRefused(weighingNothing(R"("arguments": { "slot": "querier" }, "require": { "max": 5 }, "score": { "weight": 0 })"),
                  "exactly one of 'require' and 'score'");
    ExpectRefused(weighingNothing(R"("arguments": { "slot": "querier" }, "score": { "weight": 0 })"), "what it measures is a number, so its score needs a curve");
    ExpectRefused(weighingNothing(R"("arguments": { "slot": "nobody" },
                                     "score": { "weight": 0, "curve": { "shape": "linear", "low": 0, "high": 9 } })"),
                  "'nobody' names no slot");
}

TEST(CandidateEvaluationDesc, AMisspelledKeyIsRefusedByPath)
{
    ExpectRefused(Compile(R"({ "critera": [], "generators": [ { "generator": "candidates.generator.ring",
                                                               "arguments": { "outer_radius": 3 } } ] })"),
                  "$.critera");
    ExpectRefused(Compile(R"({ "generators": [ { "generator": "candidates.generator.ring", "argments": { "outer_radius": 3 } } ] })"),
                  "$.generators[0].argments");
}

TEST(CandidateParameters, AnErrorNamesTheParametersThatSetTheStep)
{
    ExpectRefused(Compile(kRing, { { .Key = "nearest", .Value = 8.0 } }),
                  "criterion 0 'candidates.measure.distance' (set by 'nearest', 'reach'): require.min exceeds require.max");
    ExpectRefused(Compile(kRing, { { .Key = "raech", .Value = 8.0 } }), "parameter 'raech' is not declared");
    ExpectRefused(Compile(R"({ "generators": [ { "generator": "candidates.generator.ring",
                                                 "arguments": { "outer_radius": { "param": "reach" } } } ] })"),
                  "$.generators[0].arguments.outer_radius: no parameter 'reach' is declared");
    ExpectRefused(Compile(R"({ "parameters": [ { "key": "most", "default": -1 } ],
                               "generators": [ { "generator": "candidates.generator.ring", "arguments": { "outer_radius": 3 } } ],
                               "limits": { "raycasts": { "param": "most" } } })"),
                  "$.limits.raycasts: value -1 is below minimum 0 (set by 'most')");
}

TEST(CandidateParameters, ATextParameterWhereANumberGoesIsRefused)
{
    ExpectRefused(Compile(R"({ "parameters": [ { "key": "far", "type": "string", "default_text": "very" } ],
                               "generators": [ { "generator": "candidates.generator.ring",
                                                 "arguments": { "outer_radius": { "param": "far" } } } ] })"),
                  "(set by 'far'): $.outer_radius: expected number");
}

TEST(CandidateParameters, AnEvaluationDeclaresSixteenAndIsRefusedOneMore)
{
    const auto declaring = [](std::uint32_t count) {
        std::string list;
        for (std::uint32_t i = 0; i < count; ++i)
            list += std::format(R"({}{{ "key": "p_{}" }})", i == 0 ? "" : ", ", i);
        return Compile(std::format(R"({{ "parameters": [ {} ], "generators": [ {{ "generator": "candidates.generator.ring",
                                         "arguments": {{ "outer_radius": 3 }} }} ] }})", list));
    };
    EXPECT_TRUE(declaring(kMaxCandidateParameters).Ok) << declaring(kMaxCandidateParameters).Errors;
    ExpectRefused(declaring(kMaxCandidateParameters + 1), "$.parameters: at most 16 elements");
}

// Radius 5 at spacing 1 is 81 points.
TEST(CandidateParameters, AGridOfMorePointsThanTheEvaluationMayConsiderIsRefused)
{
    const auto grid = [](std::string_view generator, std::uint32_t attempts) {
        return Compile(std::format(R"({{ "parameters": [ {{ "key": "area", "default": 5 }} ],
            "generators": [ {{ "generator": "{}", "arguments": {{ "radius": {{ "param": "area" }}, "spacing": 1{} }} }} ],
            "limits": {{ "generation_attempts": {} }} }})",
                                   generator, generator.ends_with("reachable") ? R"(, "max_cost": 9)" : "", attempts));
    };
    for (const std::string_view generator : { "candidates.generator.grid", "candidates.generator.reachable" })
    {
        EXPECT_TRUE(grid(generator, 81).Ok) << grid(generator, 81).Errors;
        ExpectRefused(grid(generator, 80), std::format("generator 0 '{}' (set by 'area'): radius 5 at spacing 1 is 81 points, "
                                                       "and limits.generation_attempts is 80",
                                                       generator));
    }
}
