#pragma once

#include "handles/HandleMarks.h"
#include "handles/HandleShapes.h"
#include "input/InputEvent.h"
#include "input/InputRouter.h"
#include "interaction/IValueEditTransaction.h"
#include "viewport/PixelProjection.h"
#include "viewport/ViewportId.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// A view the handles show in, for this frame.
struct HandleView
{
    ViewportId Id;
    PixelProjection Projection;
};

struct ValueHandle
{
    // The same for as long as the handle is of the same value.
    std::string Key;
    std::string Label;
    HandleShape Shape;
    // Null when the value cannot be edited now.
    std::function<std::unique_ptr<IValueEditTransaction<float>>()> BeginEdit;
};

// The handles its owner offers, drawn, picked and dragged. A change previews
// live and is one undo step when let go or when the wheel rests; Escape, lost focus
// and the handle no longer being offered put it back.
class ValueHandles
{
public:
    using ViewSource = std::function<std::vector<HandleView>()>;
    // The first of two knobs in reach is the one taken.
    using HandleSource = std::function<std::vector<ValueHandle>()>;

    ValueHandles(ViewSource views, HandleSource handles);
    ~ValueHandles();
    ValueHandles(const ValueHandles&) = delete;
    ValueHandles& operator=(const ValueHandles&) = delete;

    // Once a frame: also what counts the frames a wheel has rested.
    [[nodiscard]] std::vector<HandleMarks> Publish();
    InputConsumed OnInput(const InputEvent& event, PointerCapture& capture);
    // No knob is under it until it next moves over a view.
    void PointerLeft() { PointerView = {}; }

    // The key of the handle being changed, or whose knob the pointer is on, as last published; else empty.
    [[nodiscard]] const std::string& PointedKey() const { return Pointed; }
    [[nodiscard]] bool IsChanging() const { return Now != Phase::Resting; }
    void Finish();
    void Cancel();

private:
    enum class Phase : std::uint8_t
    {
        Resting,
        Dragging,
        Wheeling,
    };

    struct Change
    {
        std::string Key;
        std::unique_ptr<IValueEditTransaction<float>> Edit;
        // None until something has been shown.
        std::optional<float> Shown;
    };

    InputConsumed On(const PointerMoveEvent& event, PointerCapture& capture);
    InputConsumed On(const PointerDownEvent& event, PointerCapture& capture);
    InputConsumed On(const PointerUpEvent& event, PointerCapture& capture);
    InputConsumed On(const WheelEvent& event, PointerCapture& capture);
    InputConsumed On(const KeyDownEvent& event, PointerCapture& capture);
    InputConsumed On(const FocusLostEvent& event, PointerCapture& capture);
    template <typename Event>
    InputConsumed On(const Event&, PointerCapture&)
    {
        return InputConsumed::No;
    }

    [[nodiscard]] bool Begin(const ValueHandle& handle, Phase phase);
    void Show(float value);
    void DragTo(const PixelProjection& view, Vec2d pointer);
    // From what was last shown, or from `resting` for the first turn.
    void TurnWheel(float resting, float notches, bool fine);
    // Back to resting, letting go of the pointer; what was being changed is the caller's to end.
    [[nodiscard]] Change Rest();
    [[nodiscard]] HandleMarks MarksIn(const HandleView& view, std::span<const ValueHandle> handles) const;
    [[nodiscard]] const ValueHandle* HotIn(const HandleView& view, std::span<const ValueHandle> handles) const;

    ViewSource Views;
    HandleSource Offered;
    Phase Now = Phase::Resting;
    Change Changing;
    std::string Pointed;
    int FramesRested = 0;
    Vec2d Pointer = {};
    ViewportId PointerView = {};
    std::optional<PointerCapture> Captured;
};
