#pragma once

#include "authoring/AnimationAdmissionProperties.h"
#include "authoring/AnimationEventProperties.h"

#include "documents/DocumentRef.h"
#include "workspaces/facets/SelectionFacet.h"
#include "workspaces/facets/TimelineFacet.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class AnimationClipEventsDocument;
class AnimationPreviewWorkspace;

// The Events lens: the auditioned clip's events on the card and along the deck, one of them picked.
class AnimationEventLens
{
public:
    explicit AnimationEventLens(AnimationPreviewWorkspace& workspace);

    // The auditioned clip's events; null where it has none to edit.
    [[nodiscard]] AnimationClipEventsDocument* Events() const;
    // Opens them as the clip changes.
    void FollowClip();

    [[nodiscard]] std::optional<WorkspaceSelectionFacet> Card();
    [[nodiscard]] std::vector<TimelineMark> Marks(double end) const;
    [[nodiscard]] std::vector<DocumentRef> Documents() const;

    void Pick(std::uint32_t event) { Picked = event; }
    // False when none was picked.
    bool Unpick();
    // One where the playhead is, picked.
    void AddAtPlayhead();
    [[nodiscard]] bool CanDelete() const { return Events() != nullptr && Picked.has_value(); }
    void Delete();
    // A picked event dragged along the deck, `time` in seconds.
    void MoveMark(std::uint32_t event, double time, TimelineDrag drag);
    void CancelMove();

private:
    AnimationPreviewWorkspace& Workspace;
    std::optional<std::uint32_t> Picked;
    AnimationEventProperties EventCard;
    AnimationAdmissionProperties Admissions;
    std::string FollowedClip;
};
