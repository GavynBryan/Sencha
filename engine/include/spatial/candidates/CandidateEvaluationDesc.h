#pragma once

#include <authored/AuthoredParameters.h>
#include <spatial/candidates/CandidateCatalogs.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <math/ConsiderationRule.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

// A definition compiled with no World, shared by every World that binds it.
// Authored form: docs/spatial/candidates.md.

enum class CandidateSelectionMode : std::uint8_t
{
    Best,
    TopN,
    AllQualified,
    PickFromBand,
};

struct CandidateSlotDesc
{
    std::string Name;
    bool Required = true;
    // The authored query whose places fill it, asked for the querier each run; empty when only the caller fills it.
    std::string Query{};
    JsonValue Constants{};
};

struct CandidateGeneratorStep
{
    std::string Operation;
    CandidateGeneratorHandle Handle;
    std::shared_ptr<const void> Prepared;
};

struct CandidateCriterion
{
    std::string Operation;
    CandidateMeasureHandle Handle;
    std::shared_ptr<const void> Prepared;

    CandidateCostClass Cost = CandidateCostClass::Geometric;
    CandidateAppliesTo AppliesTo = CandidateAppliesTo::Any;

    ConsiderationRule Rule;

    // Position in the authored list; scores sum in this order.
    std::uint32_t AuthoredIndex = 0;
};

// Whether the criterion's rule can score what its measure says, reporting why not. Without a
// kind the measure says it only once it is bound.
[[nodiscard]] bool CriterionScores(const CandidateCriterion& criterion, std::optional<MeasuredKind> kind,
                                   std::string_view subject, std::vector<std::string>& errors);

struct CandidateSelection
{
    CandidateSelectionMode Mode = CandidateSelectionMode::Best;
    std::uint32_t Count = 1;
    float BandWidth = 0.0f;
};

// Counts, never time, so identical inputs stop at the same place.
struct CandidateBudgets
{
    std::uint32_t Candidates = 256;
    std::uint32_t ExactNavSearches = 16;
    std::uint32_t Raycasts = 128;
    std::uint32_t ReachableRegions = 512;
    // Points generators consider, emitted or not: a failed projection counts.
    std::uint32_t GenerationAttempts = 4096;
};

struct CandidateEvaluationDesc
{
    std::string Name;
    // Index 0 is the querier; authored slots follow in authored order.
    std::vector<CandidateSlotDesc> Slots;
    std::vector<CandidateGeneratorStep> Generators;
    // Run order: cost class, then Require before Score, then authored order.
    std::vector<CandidateCriterion> Criteria;
    CandidateSelection Selection;
    CandidateBudgets Budgets;
    // What it declares, and the data it was compiled from, so whoever gives its
    // parameters other values can compile it again with them.
    std::vector<AuthoredParameter> Parameters;
    std::shared_ptr<const JsonValue> Authored;
};

// Collects every problem before returning false. A parameter not in `given` takes
// its default.
[[nodiscard]] bool CompileCandidateEvaluationDesc(const JsonValue& data,
                                                  const CandidateCatalogs& catalogs,
                                                  CandidateEvaluationDesc& out,
                                                  std::vector<std::string>& errors,
                                                  std::span<const AuthoredParameterValue> given = {});

// The authored envelope. Operation arguments are checked against each
// operation's own schema at compile, so the envelope admits any members there.
[[nodiscard]] DataSchema MakeCandidateEvaluationSchema();
