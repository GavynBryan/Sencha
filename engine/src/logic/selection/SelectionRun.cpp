#include <logic/selection/SelectionRun.h>

#include <authored/AuthoredQueryDispatcher.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/SeededPick.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
    [[nodiscard]] float NumericValue(const AuthoredValue& answer)
    {
        double number = 0.0;
        (void)answer.TryGetNumber(number);
        return static_cast<float>(number);
    }

    [[nodiscard]] bool Fits(const SelectionTable& table, const SelectionContext& context)
    {
        return !context.Entities.empty() && context.Entities.size() >= table.Entities().size()
            && (!context.Current || *context.Current < table.Options().size());
    }

    // One option's line of the trace, when there is a trace.
    class OptionTraceWriter
    {
    public:
        OptionTraceWriter(SelectionTrace* trace, std::uint32_t option, std::size_t considerations)
            : Trace(trace)
        {
            if (Trace == nullptr)
                return;
            Option = &Trace->Options[option];
            Option->Weighed = true;
            Option->FirstValue = static_cast<std::uint32_t>(Trace->Values.size());
            Trace->Values.resize(Trace->Values.size() + considerations);
        }

        void Value(std::uint32_t index, std::optional<float> value, float output) const
        {
            if (Option != nullptr)
                Trace->Values[Option->FirstValue + index] = {
                    value.value_or(0.0f), output,
                    value ? SelectionValueStatus::Measured : SelectionValueStatus::Unmeasured };
        }

        void Rejected(std::uint32_t index) const
        {
            if (Option != nullptr)
                Option->RejectedBy = index;
        }

        void Unavailable() const
        {
            if (Option != nullptr)
                Option->Unavailable = true;
        }

        void Finished(bool qualified, float score) const
        {
            if (Option == nullptr)
                return;
            Option->Qualified = qualified;
            Option->Score = score;
        }

    private:
        SelectionTrace* Trace = nullptr;
        SelectionTraceOption* Option = nullptr;
    };

    template <typename MeasureFn>
    [[nodiscard]] bool MeetsRequirements(std::span<const SelectionConsideration> considerations, MeasureFn&& measure,
                                         const OptionTraceWriter& writer)
    {
        for (std::uint32_t index = 0; index < considerations.size(); ++index)
        {
            const ConsiderationRule& rule = considerations[index].Rule;
            if (rule.Mode != ConsiderationMode::Require)
                continue;
            const std::optional<float> value = measure(considerations[index]);
            const bool passes = value ? rule.Admits(*value) : rule.UnmeasuredScore.has_value();
            writer.Value(index, value, passes ? 1.0f : 0.0f);
            if (!passes)
            {
                writer.Rejected(index);
                return false;
            }
        }
        return true;
    }

    // The weighted mean of the scored considerations, or none when one is
    // unmeasured with nothing to score it as.
    template <typename MeasureFn>
    [[nodiscard]] std::optional<float> WeightedScore(std::span<const SelectionConsideration> considerations,
                                                     MeasureFn&& measure, const OptionTraceWriter& writer)
    {
        float sum = 0.0f;
        float weights = 0.0f;
        for (std::uint32_t index = 0; index < considerations.size(); ++index)
        {
            const ConsiderationRule& rule = considerations[index].Rule;
            if (rule.Mode != ConsiderationMode::Score)
                continue;
            const std::optional<float> value = measure(considerations[index]);
            if (!value && !rule.UnmeasuredScore)
            {
                writer.Value(index, std::nullopt, 0.0f);
                writer.Rejected(index);
                return std::nullopt;
            }
            const float output = value ? rule.Output(*value) : *rule.UnmeasuredScore;
            writer.Value(index, value, output);
            sum += rule.Weight * output;
            weights += rule.Weight;
        }
        return weights > 0.0f ? sum / weights : 1.0f;
    }
}

SelectionRun::SelectionRun(const World& world, const AuthoredQueryDispatcher* queries, const SelectionTable& table,
                           const SelectionContext& context, SelectionScratch& scratch, SelectionTrace* trace)
    : Entities(world)
    , Queries(queries)
    , Table(table)
    , Context(context)
    , Scratch(scratch)
    , Trace(trace)
    , ContextFits(::Fits(table, context))
{
    if (Trace != nullptr)
    {
        Trace->Options.assign(ContextFits ? table.Options().size() : 0, {});
        Trace->Values.clear();
        Trace->Result = {};
    }
    Scratch.Answers.assign(table.Questions().size(), {});
    Scratch.Weights.assign(table.Options().size(), std::nullopt);
}

std::optional<float> SelectionRun::Measure(const SelectionConsideration& consideration)
{
    SelectionAnswer& answer = Scratch.Answers[consideration.Question];
    if (!std::exchange(answer.Asked, true))
        answer.Value = Ask(Table.Questions()[consideration.Question]);
    return answer.Value;
}

std::optional<float> SelectionRun::Ask(const SelectionQuestion& question)
{
    if (Queries == nullptr)
        return std::nullopt;

    Scratch.Arguments = question.Call.Arguments;
    for (std::size_t index = 0; index < question.EntitySlots.size(); ++index)
    {
        const EntityId entity = Context.Entities[question.Entities[index]];
        if (!entity.IsValid())
            return std::nullopt;
        Scratch.Arguments.Set(question.EntitySlots[index], AuthoredValue::Entity(entity));
    }
    if (Queries->Evaluate(question.Call.Query, Scratch.Arguments.Values(), Scratch.Answer)
        != AuthoredQueryStatus::Value)
        return std::nullopt;
    return NumericValue(Scratch.Answer);
}

const SelectionWeight& SelectionRun::Weigh(std::uint32_t option)
{
    std::optional<SelectionWeight>& weight = Scratch.Weights[option];
    if (weight)
        return *weight;
    const std::span<const SelectionConsideration> considerations = Table.Options()[option].Considerations;
    const OptionTraceWriter writer(Trace, option, considerations.size());
    const bool unavailable = option < 64 && (Context.Unavailable >> option & 1u) != 0;
    if (unavailable)
        writer.Unavailable();
    const auto measure = [this](const SelectionConsideration& consideration) { return Measure(consideration); };
    const std::optional<float> score = !unavailable && MeetsRequirements(considerations, measure, writer)
        ? WeightedScore(considerations, measure, writer)
        : std::nullopt;
    weight = SelectionWeight{ .Qualified = score.has_value(), .Score = score.value_or(0.0f) };
    writer.Finished(weight->Qualified, weight->Score);
    return *weight;
}

bool SelectionRun::Interrupted() const
{
    const GameplayTagQuery* interrupt = Table.Interrupt();
    if (interrupt == nullptr)
        return false;
    const GameplayTagContainer* tags = Entities.TryGet<GameplayTagContainer>(Context.Entities[0]);
    const GameplayTagRegistry* registry = Entities.TryGetResource<GameplayTagRegistry>();
    return tags != nullptr && registry != nullptr && interrupt->Matches(*tags, *registry);
}

// The one that wins if nothing holds the current one: the best, ties to the earlier, or the first that qualifies.
std::optional<std::uint32_t> SelectionRun::Leader(const SelectionGroup& group)
{
    std::optional<std::uint32_t> leader;
    for (std::uint32_t index = group.First; group.Contains(index); ++index)
    {
        const SelectionWeight& weight = Weigh(index);
        if (weight.Qualified && (!leader || weight.Score > Weigh(*leader).Score))
            leader = index;
        if (leader && group.Mode == SelectionMode::First)
            break;
    }
    return leader;
}

std::uint32_t SelectionRun::PickFromBand(const SelectionGroup& group, std::uint32_t best)
{
    const float floor = Weigh(best).Score - group.BandWidth;
    SeededBandPick band(Context.Seed);
    std::uint32_t pick = best;
    for (std::uint32_t index = group.First; group.Contains(index); ++index)
        if (Weigh(index).Qualified && Weigh(index).Score >= floor && band.Offer(index))
            pick = index;
    return pick;
}

SelectionResult SelectionRun::Decide(const SelectionGroup& group)
{
    SelectionResult result;
    result.Interrupted = Interrupted();
    const auto finish = [&](std::uint32_t option, SelectionDecision decision) {
        result.Status = SelectionStatus::Success;
        result.Option = option;
        result.Score = Weigh(option).Score;
        result.Decision = decision;
    };
    const std::optional<std::uint32_t> held =
        Context.Current && group.Contains(*Context.Current) && Weigh(*Context.Current).Qualified ? Context.Current
                                                                                                : std::nullopt;
    const std::optional<std::uint32_t> leader = Leader(group);
    if (held && !result.Interrupted && Context.CurrentSeconds < Table.Options()[*held].CommitSeconds)
        finish(*held, SelectionDecision::Committed);
    else if (!leader)
        result.Status = SelectionStatus::NoneQualified;
    else if (held && *leader != *held && group.Mode != SelectionMode::First
             && Weigh(*leader).Score < Weigh(*held).Score + group.SwitchMargin)
        finish(*held, SelectionDecision::WithinMargin);
    else if (group.Mode == SelectionMode::PickFromBand)
        finish(PickFromBand(group, *leader), SelectionDecision::Chosen);
    else
        finish(*leader, SelectionDecision::Chosen);
    return result;
}

SelectionResult SelectionRun::Choose(const SelectionGroup& group)
{
    const SelectionResult result = ContextFits ? Decide(group) : SelectionResult{};
    if (Trace != nullptr)
        Trace->Result = result;
    return result;
}

void SelectionRun::AskAgain(std::span<const std::uint32_t> questions)
{
    if (questions.empty())
        return;
    for (const std::uint32_t question : questions)
        Scratch.Answers[question] = {};
    const auto forgotten = [&](const SelectionConsideration& asked) {
        return std::ranges::find(questions, asked.Question) != questions.end();
    };
    for (std::size_t option = 0; option < Scratch.Weights.size(); ++option)
        if (std::ranges::any_of(Table.Options()[option].Considerations, forgotten))
            Scratch.Weights[option].reset();
}

SelectionGroup WholeTable(const SelectionTable& table)
{
    return { .First = 0,
             .Count = static_cast<std::uint32_t>(table.Options().size()),
             .Mode = table.Mode(),
             .SwitchMargin = table.SwitchMargin(),
             .BandWidth = table.BandWidth() };
}

namespace
{
    std::string DescribeValue(const SelectionTrace& trace, const SelectionTable& table, std::uint32_t option,
                              std::uint32_t consideration)
    {
        const std::string& reads = table.Questions()[table.Options()[option].Considerations[consideration].Question].Query;
        const SelectionTraceValue& value = trace.Values[trace.Options[option].FirstValue + consideration];
        return value.Status == SelectionValueStatus::Measured ? std::format("{} = {:.3f}", reads, value.Value)
                                                              : std::format("{}, which has no value", reads);
    }
}

std::string DescribeSelectionOption(const SelectionTrace& trace, const SelectionTable& table, std::uint32_t option)
{
    const SelectionTraceOption& traced = trace.Options[option];
    if (traced.Unavailable)
        return "unavailable";
    if (traced.Qualified)
        return std::format("score {:.3f}", traced.Score);
    return traced.RejectedBy ? "disqualified by " + DescribeValue(trace, table, option, *traced.RejectedBy) : "disqualified";
}

std::string DescribeRequirements(const SelectionTrace& trace, const SelectionTable& table, std::uint32_t option)
{
    const std::vector<SelectionConsideration>& considerations = table.Options()[option].Considerations;
    std::string text;
    for (std::uint32_t index = 0; index < considerations.size(); ++index)
        if (considerations[index].Rule.Mode == ConsiderationMode::Require)
            text += (text.empty() ? "" : ", ") + DescribeValue(trace, table, option, index);
    return text;
}

std::string DescribeSelectionTrace(const SelectionTrace& trace, const SelectionTable& table, const SelectionGroup& group)
{
    if (trace.Options.empty())
        return {};
    std::string text;
    for (std::uint32_t option = group.First; group.Contains(option); ++option)
        if (trace.Options[option].Weighed)
            text += std::format("  {}: {}\n", table.Options()[option].Name, DescribeSelectionOption(trace, table, option));
    return text;
}
