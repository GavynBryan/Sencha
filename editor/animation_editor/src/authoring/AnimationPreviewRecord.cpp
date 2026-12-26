#include "authoring/AnimationPreviewRecord.h"

#include <algorithm>
#include <iterator>

namespace
{
bool SameRequest(const AnimRequest& a, const AnimRequest& b)
{
    return a.Id == b.Id && a.Intent == b.Intent && a.SourceTag == b.SourceTag
        && a.StartTick == b.StartTick && a.FixedTicks == b.FixedTicks
        && std::equal(std::begin(a.Params), std::end(a.Params), std::begin(b.Params))
        && a.CancelTick == b.CancelTick && a.TailUntilTick == b.TailUntilTick
        && a.AnchorSectionStartTick == b.AnchorSectionStartTick && a.Layers == b.Layers
        && a.Lifetime == b.Lifetime && a.CancelReason == b.CancelReason
        && a.AnchorSection == b.AnchorSection && a.Occupied == b.Occupied;
}

bool SameDecision(const AnimDecisionRecord& a, const AnimDecisionRecord& b)
{
    return a.Tick == b.Tick && a.Cause == b.Cause && a.Layer == b.Layer
        && a.Request == b.Request && a.Intent == b.Intent && a.CancelReason == b.CancelReason
        && a.RejectReason == b.RejectReason && a.Reason == b.Reason && a.Rule == b.Rule
        && a.PreviousRule == b.PreviousRule && a.Behavior == b.Behavior && a.Row == b.Row
        && a.Content == b.Content && a.EventKey == b.EventKey && a.EventOutcome == b.EventOutcome
        && a.Answer.Status == b.Answer.Status && a.Answer.Detail == b.Answer.Detail
        && a.Section == b.Section && a.PreviousSection == b.PreviousSection;
}

template <typename T, typename F>
bool SameRange(const std::vector<T>& a, const std::vector<T>& b, F same)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), same);
}
} // namespace

bool SameAnimationPreviewTick(const AnimationPreviewTickRecord& a, const AnimationPreviewTickRecord& b)
{
    const auto sameLayer = [](const AnimationPreviewLayerRecord& x, const AnimationPreviewLayerRecord& y) {
        return x.Winner == y.Winner && x.Behavior == y.Behavior && x.Latch == y.Latch && x.Row == y.Row
            && x.Content == y.Content && x.Clip == y.Clip && x.TimeSeconds == y.TimeSeconds
            && x.ContentComplete == y.ContentComplete && x.Flow.Section == y.Flow.Section
            && x.Flow.SectionStartTick == y.Flow.SectionStartTick && x.Flow.LoopCount == y.Flow.LoopCount
            && x.Flow.Phase == y.Flow.Phase && x.Weight == y.Weight && x.WeightRule == y.WeightRule
            && SameRange(x.Verdicts, y.Verdicts, [](const AnimRuleVerdict& p, const AnimRuleVerdict& q) {
                   return p.Kind == q.Kind && p.Stayed == q.Stayed && p.Evaluation.FailedRow == q.Evaluation.FailedRow;
               });
    };
    return a.Tick == b.Tick && a.Facts == b.Facts && a.FactsExact == b.FactsExact
        && SameRange(a.Requests, b.Requests, SameRequest)
        && SameRange(a.Decisions, b.Decisions, SameDecision) && a.Actions == b.Actions
        && SameRange(a.Layers, b.Layers, sameLayer) && a.Invocations == b.Invocations
        && SameRange(a.Pose, b.Pose, [](const Transform3f& x, const Transform3f& y) { return x == y; })
        && a.Movement == b.Movement;
}
