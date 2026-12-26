#include "authoring/AnimationEventLens.h"

#include "authoring/AnimationLens.h"
#include "authoring/AnimationPreviewWorkspace.h"
#include "authoring/AnimationTimelineLanes.h"

#include <assets/cook/MeshImportSettings.h>

#include <algorithm>
#include <utility>

AnimationEventLens::AnimationEventLens(AnimationPreviewWorkspace& workspace)
    : Workspace(workspace)
    , EventCard(workspace, [this] { return Picked; })
    , Admissions(workspace)
{
}

AnimationClipEventsDocument* AnimationEventLens::Events() const
{
    AnimationClipEventsDocument* document = Workspace.ClipEvents.Active();
    return document != nullptr && document->ClipPath() == Workspace.Audition.ClipPath ? document : nullptr;
}

void AnimationEventLens::FollowClip()
{
    const std::string& clip = Workspace.Audition.ClipPath;
    if (clip == FollowedClip)
        return;
    FollowedClip = clip;
    Picked.reset();
    if (clip.empty() || !MeshClipSourceOf(clip).has_value())
        return;
    CancelMove();
    Workspace.DocumentError.clear();
    (void)Workspace.ClipEvents.OpenOrFocus(clip, Workspace.DocumentError);
}

std::optional<WorkspaceSelectionFacet> AnimationEventLens::Card()
{
    const AnimationClipEventsDocument* document = Events();
    if (document == nullptr)
        return std::nullopt;
    const AnimationClipEvent* event = Picked ? document->Find(*Picked) : nullptr;
    return WorkspaceSelectionFacet{
        .Title = event == nullptr ? Workspace.ClipEvents.DocumentLabel(document->ClipPath()) : EventLabel(*event),
        .Actions = { "animation.event.add", "edit.delete", "file.save", std::string(kCloseAnimationDocument) },
        .Sections = { { .Heading = {}, .Source = &EventCard } },
        .Details = { { .Heading = "Admissions", .Source = &Admissions } } };
}

std::vector<TimelineMark> AnimationEventLens::Marks(double end) const
{
    const AnimationClipEventsDocument* document = Events();
    return document != nullptr ? AnimationEventMarks(*document, end, Picked) : std::vector<TimelineMark>{};
}

std::vector<DocumentRef> AnimationEventLens::Documents() const
{
    const AnimationClipEventsDocument* document = Events();
    return document != nullptr ? std::vector{ Workspace.ClipEvents.RefOf(*document) } : std::vector<DocumentRef>{};
}

bool AnimationEventLens::Unpick()
{
    return std::exchange(Picked, std::nullopt).has_value();
}

void AnimationEventLens::AddAtPlayhead()
{
    AnimationClipEventsDocument* document = Events();
    if (document == nullptr)
        return;
    AnimationClipEvent event;
    event.Time = static_cast<float>(std::clamp(Workspace.Audition.Session.NormalizedTime(), 0.0, 1.0));
    const AnimBoundRig* rig = Workspace.Rig.Simulation.Rig();
    event.Binding = rig != nullptr && rig->Bindings.Size() > 0 ? rig->Bindings.All().front().KeyText : "anim.event";
    Picked = Workspace.ClipEvents.Add(*document, std::move(event));
}

void AnimationEventLens::Delete()
{
    if (AnimationClipEventsDocument* document = Events(); document != nullptr && Picked)
        Workspace.ClipEvents.Remove(*document, *Picked);
    Picked.reset();
}

void AnimationEventLens::MoveMark(std::uint32_t event, double time, TimelineDrag drag)
{
    AnimationClipEventsDocument* document = Events();
    const double duration = Workspace.Audition.Session.Duration();
    if (document == nullptr || duration <= 0.0)
        return;
    if (drag == TimelineDrag::Cancel)
    {
        Workspace.ClipEvents.CancelEdit(*document);
        return;
    }
    if (drag != TimelineDrag::Begin && document->EditingKey() != event)
        return;
    Workspace.ClipEvents.PreviewTime(*document, event, time / duration);
    if (drag == TimelineDrag::End)
        Workspace.ClipEvents.CommitEdit(*document);
}

void AnimationEventLens::CancelMove()
{
    Workspace.ClipEvents.CancelDocumentEdits();
}
