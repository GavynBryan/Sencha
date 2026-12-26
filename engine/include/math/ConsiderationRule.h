#pragma once

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <math/ResponseCurve.h>
#include <math/ValueBounds.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// How one measured value bears on a choice, authored the same way by selection
// tables and candidate evaluations: docs/gameplay/selection.md.

enum class ConsiderationMode : std::uint8_t
{
    // Disqualifies when the value lies outside [Min, Max].
    Require,
    // Maps the value through Curve, or asks whether it is Expect, and weights it.
    Score,
};

// What a measured value says, and so what may score it.
enum class MeasuredKind : std::uint8_t
{
    // In units of its own; a curve says how much each amount is worth.
    Number,
    // Already in [0, 1]; scores as it is unless a curve is given.
    Fraction,
    // 1 or 0; the answer that earns the weight is named, and there is no curve.
    YesOrNo,
};

// What a value answered or authored as `kind` measures; none when it is no measure.
[[nodiscard]] std::optional<MeasuredKind> MeasuredKindOf(DataFieldKind kind);

struct ConsiderationRule
{
    ConsiderationMode Mode = ConsiderationMode::Score;
    ValueBounds Bounds;
    std::optional<ResponseCurve> Curve;
    std::optional<bool> Expect;
    float Weight = 1.0f;
    // A value that could not be measured disqualifies unless this is set.
    std::optional<float> UnmeasuredScore;

    [[nodiscard]] bool Admits(double value) const { return Bounds.Admits(value); }
    [[nodiscard]] float Output(float value) const;
    // A score of weight 0 changes no choice, so whoever compiled it leaves it out.
    [[nodiscard]] bool WeighsNothing() const { return Mode == ConsiderationMode::Score && Weight == 0.0f; }

    bool operator==(const ConsiderationRule&) const = default;
};

// Reads the `require`, `score` and `unmeasured` members of `step`.
[[nodiscard]] bool CompileConsiderationRule(const JsonValue& step, ConsiderationRule& out, std::string_view subject,
                                            std::vector<std::string>& errors);

// Empty, or why `rule` cannot score what `kind` measures. Without a kind it is one an authored
// query answers, not known which until the rule binds and it is asked again.
[[nodiscard]] std::string ConsiderationScoreProblem(const ConsiderationRule& rule, std::optional<MeasuredKind> kind);
// The same of a rule as it is written, compiled or not.
[[nodiscard]] std::string ConsiderationScoreProblem(const JsonValue& step, MeasuredKind kind);

// The schema of the members CompileConsiderationRule reads.
[[nodiscard]] std::vector<DataFieldSchema> MakeConsiderationRuleFields(std::string unmeasuredSummary);

// Whether a rule about what `kind` measures has a use for the member at `path` in the step:
// "score.curve", "require.expect". True for whatever does not depend on it.
[[nodiscard]] bool ConsiderationTakes(MeasuredKind kind, std::string_view path);
