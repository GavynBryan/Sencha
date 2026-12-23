#pragma once

#include <graphics/FrameScratchRing.h>
#include <graphics/RenderExtent.h>
#include <graphics/RenderTargetId.h>
#include <render/FrameComposition.h>
#include <render/LinkedViewFrame.h>
#include <render/RenderViewRecords.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

// Which of the frame's chosen views draw, and the order they record in: the device-free
// half of the offscreen linked view feature. docs/renderer/linked-views.md, "Limits".

// The frame scratch one view takes: what it cannot draw without (its view
// uniform block, instance stream and the surfaces over its walls' openings)
// and what it can drop (particles, mesh particles and decals).
struct LinkedViewScratchNeeds
{
    ScratchNeed Essential{};
    ScratchNeed Optional{};
};

enum class LinkedViewAdmission : std::uint8_t
{
    Dropped,
    // Drawn without its particles and decals.
    WithoutOptional,
    Whole,
};

struct LinkedViewTarget
{
    RenderTargetId Id{};
    RenderExtent Extent{};
    std::uint32_t Bindless = kNoLinkedViewTarget;
};

// Where a view slot's target comes from: the recorder, or a table in a test.
struct LinkedViewTargetSource
{
    std::optional<LinkedViewTarget> (*Acquire)(void* self, std::size_t slot) = nullptr;
    void* Self = nullptr;
};

class LinkedViewDrawPlan
{
public:
    // In the order chosen, so a view's parent is decided first. A view draws when the
    // view it is seen in drew, its scratch fits beside what `main` cannot draw without and
    // the views drawn before it, and its target is acquired; it sheds its optional work when
    // that does not fit beside all of `main`. Only a view that draws reserves scratch, and a
    // target is asked for only when the scratch fits.
    void Decide(std::span<LinkedView> views, const ScratchRoom& room, const LinkedViewScratchNeeds& main,
                std::span<const LinkedViewScratchNeeds> needs, LinkedViewTargetSource targets);

    // Declares every drawn view, each depending on the drawn views seen in it, so
    // `composition` records a view's children before it samples them. `bodies` is
    // the record body of each slot.
    void Declare(std::span<const LinkedView> views, const RenderViewRecords& records,
                 std::span<const FrameViewRecord> bodies, FrameComposition& composition);

    [[nodiscard]] LinkedViewAdmission AdmissionOf(const LinkedView& view) const { return Admissions[view.Record]; }
    [[nodiscard]] const LinkedViewTarget& TargetOf(const LinkedView& view) const { return Targets[view.Record]; }

private:
    // By record: the main view's is always whole.
    std::array<LinkedViewAdmission, kMaxRenderViews> Admissions{};
    std::array<LinkedViewTarget, kMaxRenderViews> Targets{};
    std::array<DependencyPointId, kMaxRenderViews> Recorded{};
};
