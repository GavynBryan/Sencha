#include <math/ConsiderationRule.h>

#include <core/metadata/DataSchemaFields.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace
{
    bool CompileScore(const JsonValue& score, ConsiderationRule& rule, std::string_view subject,
                      std::vector<std::string>& errors)
    {
        rule.Weight = static_cast<float>(score.NumberOr("weight", 1.0));
        if (!(rule.Weight >= 0.0f) || !std::isfinite(rule.Weight))
        {
            errors.push_back(std::format("{}: a score weight is finite and at least 0", subject));
            return false;
        }
        if (const JsonValue* curve = score.Find("curve"))
        {
            std::string problem;
            rule.Curve = ReadResponseCurve(*curve, problem);
            if (!rule.Curve)
            {
                errors.push_back(std::format("{}: {}", subject, problem));
                return false;
            }
        }
        if (const JsonValue* expect = score.Find("expect"))
            rule.Expect = expect->AsBool();
        return true;
    }

    // Which of the two ways to score an answer a rule gives.
    struct ScoredBy
    {
        bool Curve = false;
        bool Expect = false;
    };

    [[nodiscard]] std::string ScoreProblem(ScoredBy given, std::optional<MeasuredKind> kind)
    {
        if (!kind)
            return given.Curve == given.Expect ? "is a number or a yes or no, so its score has either a curve or 'expect'"
                                               : std::string{};
        if (kind == MeasuredKind::YesOrNo)
            return given.Curve || !given.Expect
                ? "is a yes or no, so its score has no curve: 'expect' says which answer earns the weight"
                : std::string{};
        if (given.Expect)
            return "is a number, so its score has no 'expect': a curve says what each amount is worth";
        return kind == MeasuredKind::Number && !given.Curve ? "is a number, so its score needs a curve" : std::string{};
    }

    [[nodiscard]] DataFieldSchema OptionalField(DataFieldKind kind, std::string key, std::string display)
    {
        return DataField::Field(std::move(key), kind, std::move(display), {}, false);
    }
}

std::optional<MeasuredKind> MeasuredKindOf(DataFieldKind kind)
{
    if (kind == DataFieldKind::Bool)
        return MeasuredKind::YesOrNo;
    return IsNumberKind(kind) ? std::optional(MeasuredKind::Number) : std::nullopt;
}

float ConsiderationRule::Output(float value) const
{
    if (Expect)
        return (value != 0.0f) == *Expect ? 1.0f : 0.0f;
    return Curve ? EvaluateResponseCurve(*Curve, value) : std::clamp(value, 0.0f, 1.0f);
}

std::string ConsiderationScoreProblem(const ConsiderationRule& rule, std::optional<MeasuredKind> kind)
{
    return rule.Mode == ConsiderationMode::Score
        ? ScoreProblem({ .Curve = rule.Curve.has_value(), .Expect = rule.Expect.has_value() }, kind)
        : std::string{};
}

std::string ConsiderationScoreProblem(const JsonValue& step, MeasuredKind kind)
{
    const JsonValue* score = step.IsObject() ? step.Find("score") : nullptr;
    return score != nullptr && score->IsObject()
        ? ScoreProblem({ .Curve = score->Find("curve") != nullptr, .Expect = score->Find("expect") != nullptr }, kind)
        : std::string{};
}

bool CompileConsiderationRule(const JsonValue& step, ConsiderationRule& out, std::string_view subject,
                              std::vector<std::string>& errors)
{
    const JsonValue* require = step.Find("require");
    const JsonValue* score = step.Find("score");
    if ((require == nullptr) == (score == nullptr))
    {
        errors.push_back(std::format("{}: exactly one of 'require' and 'score'", subject));
        return false;
    }
    out.Mode = require != nullptr ? ConsiderationMode::Require : ConsiderationMode::Score;
    const bool ok = require != nullptr ? ReadValueBounds(*require, out.Bounds, subject, errors)
                                       : CompileScore(*score, out, subject, errors);
    if (const JsonValue* unmeasured = step.Find("unmeasured"))
        out.UnmeasuredScore = static_cast<float>(unmeasured->NumberOr("score", 0.0));
    return ok;
}

std::vector<DataFieldSchema> MakeConsiderationRuleFields(std::string unmeasuredSummary)
{
    DataFieldSchema require = MakeValueBoundsField("require", "Require");

    DataFieldSchema score = OptionalField(DataFieldKind::Record, "score", "Score");
    DataFieldSchema curve = MakeResponseCurveField("curve", "Curve");
    curve.Required = false;
    score.Children.push_back(std::move(curve));
    DataFieldSchema expect = OptionalField(DataFieldKind::Bool, "expect", "Expect");
    expect.Summary = "For a yes or no, the answer that earns the weight. A number has a curve instead.";
    score.Children.push_back(std::move(expect));
    DataFieldSchema weight = OptionalField(DataFieldKind::Float, "weight", "Weight");
    weight.Default = 1.0;
    score.Children.push_back(std::move(weight));

    DataFieldSchema unmeasured = OptionalField(DataFieldKind::Record, "unmeasured", "When unmeasured");
    unmeasured.Summary = std::move(unmeasuredSummary);
    DataFieldSchema unmeasuredScore = DataField::Field("score", DataFieldKind::Float, "Score", {});
    unmeasuredScore.Numeric.Minimum = 0.0;
    unmeasuredScore.Numeric.Maximum = 1.0;
    unmeasured.Children.push_back(std::move(unmeasuredScore));

    std::vector<DataFieldSchema> fields;
    fields.push_back(std::move(require));
    fields.push_back(std::move(score));
    fields.push_back(std::move(unmeasured));
    return fields;
}

bool ConsiderationTakes(MeasuredKind kind, std::string_view path)
{
    if (path == "score.curve" || path == "require.min" || path == "require.max")
        return kind != MeasuredKind::YesOrNo;
    if (path == "score.expect")
        return kind == MeasuredKind::YesOrNo;
    return path != "require.expect" || kind != MeasuredKind::Number;
}
