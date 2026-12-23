#include <render/LinkedViewDrawPlan.h>

#include <string_view>

namespace
{
[[nodiscard]] LinkedViewAdmission Admit(const ScratchRoom& room, const ScratchNeed& reserved,
                                        const ScratchNeed& mainOptional, const LinkedViewScratchNeeds& needs)
{
    const ScratchNeed essential = CombinedNeed(reserved, needs.Essential);
    if (FitsScratch(room, CombinedNeed(essential, CombinedNeed(needs.Optional, mainOptional))))
        return LinkedViewAdmission::Whole;
    return FitsScratch(room, essential) ? LinkedViewAdmission::WithoutOptional : LinkedViewAdmission::Dropped;
}
} // namespace

void LinkedViewDrawPlan::Decide(std::span<LinkedView> views, const ScratchRoom& room,
                                const LinkedViewScratchNeeds& main,
                                std::span<const LinkedViewScratchNeeds> needs, LinkedViewTargetSource targets)
{
    Admissions.fill(LinkedViewAdmission::Dropped);
    Admissions[kMainRenderView] = LinkedViewAdmission::Whole;
    ScratchNeed reserved = main.Essential;
    for (std::size_t slot = 0; slot < views.size(); ++slot)
    {
        LinkedView& view = views[slot];
        if (view.Record >= Admissions.size() || view.Parent >= view.Record
            || Admissions[view.Parent] == LinkedViewAdmission::Dropped)
        {
            view.Outcome = LinkedViewOutcome::ParentNotDrawn;
            continue;
        }
        const LinkedViewScratchNeeds need = slot < needs.size() ? needs[slot] : LinkedViewScratchNeeds{};
        const LinkedViewAdmission admission = Admit(room, reserved, main.Optional, need);
        if (admission == LinkedViewAdmission::Dropped)
        {
            view.Outcome = LinkedViewOutcome::NoScratch;
            continue;
        }
        const std::optional<LinkedViewTarget> target =
            targets.Acquire != nullptr ? targets.Acquire(targets.Self, slot) : std::nullopt;
        if (!target)
        {
            view.Outcome = LinkedViewOutcome::NoTarget;
            continue;
        }
        reserved = CombinedNeed(reserved, need.Essential);
        if (admission == LinkedViewAdmission::Whole)
            reserved = CombinedNeed(reserved, need.Optional);
        Admissions[view.Record] = admission;
        Targets[view.Record] = *target;
        view.Outcome = LinkedViewOutcome::Drawn;
        view.TargetBindless = target->Bindless;
    }
}

void LinkedViewDrawPlan::Declare(std::span<const LinkedView> views, const RenderViewRecords& records,
                                 std::span<const FrameViewRecord> bodies, FrameComposition& composition)
{
    static constexpr std::array<std::string_view, kMaxLinkedViews> kRecordedNames{
        "linked_view_0", "linked_view_1", "linked_view_2", "linked_view_3",
        "linked_view_4", "linked_view_5", "linked_view_6", "linked_view_7",
    };
    static_assert(!kRecordedNames.back().empty(), "a point name for every view slot");
    // Deepest first: a view's record comes after the record of the view it is seen in.
    for (std::size_t slot = views.size(); slot-- > 0;)
    {
        const LinkedView& view = views[slot];
        if (view.Outcome != LinkedViewOutcome::Drawn || slot >= bodies.size() || view.Record >= records.Count())
            continue;
        std::array<DependencyPointId, kMaxLinkedViews> seenInIt{};
        std::size_t seen = 0;
        for (const LinkedView& child : views.subspan(slot + 1))
            if (child.Parent == view.Record && child.Outcome == LinkedViewOutcome::Drawn)
                seenInIt[seen++] = Recorded[child.Record];
        Recorded[view.Record] = composition.DeclarePoint(kRecordedNames[slot]);
        composition.AddView({
            .View = { .Name = "linked_view", .Target = Targets[view.Record].Id, .Camera = records[view.Record].Camera },
            .Record = bodies[slot],
            .Produces = Recorded[view.Record],
            .DependsOn = std::span<const DependencyPointId>(seenInIt).first(seen),
        });
    }
}
