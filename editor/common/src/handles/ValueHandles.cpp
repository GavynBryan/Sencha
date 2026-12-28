#include "handles/ValueHandles.h"

#include "EditorTheme.h"
#include "ui/EditorUiStyle.h"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
#include <utility>
#include <variant>

namespace
{
// Frames without a wheel turn after which a wheeled change is one step.
constexpr int kRestFrames = 20;
// How near the pointer must be, in design pixels, to take a knob or to wheel over a number.
constexpr float kKnobReachDp = 12.0f;
constexpr float kWheelReachDp = 24.0f;

const HandleView* ViewUnder(std::span<const HandleView> views, ViewportId id, Vec2d pointer)
{
    const auto found = std::ranges::find_if(views, [&](const HandleView& view) {
        return id.IsValid() ? view.Id == id : view.Projection.Region().Contains(pointer);
    });
    return found != views.end() ? &*found : nullptr;
}

const ValueHandle* HandleKeyed(std::span<const ValueHandle> handles, std::string_view key)
{
    const auto found = std::ranges::find(handles, key, &ValueHandle::Key);
    return found != handles.end() ? &*found : nullptr;
}

// In pixels. Endless for a point behind the view.
float DistanceFrom(Vec2d pointer, const Vec3d& point, const PixelProjection& view)
{
    const std::optional<ProjectedPoint> at = view.WorldToPixel(point);
    return at ? (at->Pixel - pointer).Magnitude() : std::numeric_limits<float>::infinity();
}

const ValueHandle* KnobUnder(std::span<const ValueHandle> handles, const PixelProjection& view, Vec2d pointer)
{
    const ValueHandle* under = nullptr;
    float nearest = EditorUi::Px(kKnobReachDp);
    for (const ValueHandle& handle : handles)
        if (const std::optional<Vec3d> knob = HandleKnobPoint(handle.Shape, view))
            if (const float away = DistanceFrom(pointer, *knob, view); away < nearest)
            {
                nearest = away;
                under = &handle;
            }
    return under;
}
} // namespace

ValueHandles::ValueHandles(ViewSource views, HandleSource handles)
    : Views(std::move(views))
    , Offered(std::move(handles))
{
}

// Leaves the pointer alone: the router may have gone first.
ValueHandles::~ValueHandles()
{
    if (Changing.Edit != nullptr)
        Changing.Edit->Cancel();
}

std::vector<HandleMarks> ValueHandles::Publish()
{
    if (Now == Phase::Wheeling && ++FramesRested >= kRestFrames)
        Finish();
    const std::vector<ValueHandle> handles = Offered();
    if (IsChanging() && HandleKeyed(handles, Changing.Key) == nullptr)
        Cancel();
    std::vector<HandleMarks> marks;
    Pointed = IsChanging() ? Changing.Key : std::string{};
    if (handles.empty())
        return marks;
    for (const HandleView& view : Views())
    {
        if (const ValueHandle* hot = HotIn(view, handles))
            Pointed = hot->Key;
        marks.push_back(MarksIn(view, handles));
    }
    return marks;
}

const ValueHandle* ValueHandles::HotIn(const HandleView& view, std::span<const ValueHandle> handles) const
{
    const bool hovers = Now == Phase::Resting && PointerView == view.Id;
    return hovers ? KnobUnder(handles, view.Projection, Pointer) : HandleKeyed(handles, Changing.Key);
}

HandleMarks ValueHandles::MarksIn(const HandleView& view, std::span<const ValueHandle> handles) const
{
    HandleMarks marks{ .Viewport = view.Id, .Strokes = {}, .Knobs = {}, .Readouts = {} };
    const ValueHandle* hot = HotIn(view, handles);
    for (const ValueHandle& handle : handles)
    {
        const std::optional<Vec3d> knob = HandleKnobPoint(handle.Shape, view.Projection);
        if (knob)
        {
            AppendHandleStrokes(handle.Shape, view.Projection,
                                &handle == hot ? EditorTheme::DialRimHot : EditorTheme::DialRim, marks.Strokes);
            marks.Knobs.push_back({ .World = *knob, .Hot = &handle == hot,
                                    .OfAngle = MeasuresAngle(handle.Shape) });
        }
        if (&handle != hot)
            continue;
        const auto* wheeled = std::get_if<WheeledNumber>(&handle.Shape);
        if (const std::optional<Vec3d> at = wheeled != nullptr ? std::optional(wheeled->Centre) : knob)
            marks.Readouts.push_back({ .World = *at, .Text = HandleReadoutText(handle.Label, handle.Shape) });
    }
    return marks;
}

InputConsumed ValueHandles::OnInput(const InputEvent& event, PointerCapture& capture)
{
    return std::visit([&](const auto& kind) { return On(kind, capture); }, event);
}

InputConsumed ValueHandles::On(const PointerMoveEvent& event, PointerCapture&)
{
    const std::vector<HandleView> views = Views();
    const HandleView* view = ViewUnder(views, event.Viewport, event.Position);
    Pointer = event.Position;
    PointerView = view != nullptr ? view->Id : ViewportId{};
    if (Now != Phase::Dragging)
        return InputConsumed::No;
    if (view != nullptr)
        DragTo(view->Projection, Pointer);
    return InputConsumed::Yes;
}

InputConsumed ValueHandles::On(const PointerDownEvent& event, PointerCapture& capture)
{
    if (Now == Phase::Dragging)
        return InputConsumed::Yes;
    Finish();
    if (event.Button != MouseButton::Left)
        return InputConsumed::No;
    const std::vector<HandleView> views = Views();
    const HandleView* view = ViewUnder(views, event.Viewport, event.Position);
    if (view == nullptr)
        return InputConsumed::No;
    const std::vector<ValueHandle> handles = Offered();
    const ValueHandle* knob = KnobUnder(handles, view->Projection, event.Position);
    if (knob == nullptr || !Begin(*knob, Phase::Dragging))
        return InputConsumed::No;
    PointerView = view->Id;
    capture.Acquire(PointerCaptureKind::Exclusive, view->Id);
    Captured.emplace(capture);
    return InputConsumed::Yes;
}

InputConsumed ValueHandles::On(const PointerUpEvent& event, PointerCapture&)
{
    if (Now != Phase::Dragging || event.Button != MouseButton::Left)
        return InputConsumed::No;
    Finish();
    return InputConsumed::Yes;
}

InputConsumed ValueHandles::On(const WheelEvent& event, PointerCapture&)
{
    if (Now == Phase::Dragging)
        return InputConsumed::Yes;
    const std::vector<HandleView> views = Views();
    const HandleView* view = ViewUnder(views, {}, Pointer);
    const std::vector<ValueHandle> handles = Offered();
    const auto wheeled = std::ranges::find_if(
        handles, [](const ValueHandle& handle) { return std::holds_alternative<WheeledNumber>(handle.Shape); });
    if (view == nullptr || wheeled == handles.end())
        return InputConsumed::No;
    const WheeledNumber& number = std::get<WheeledNumber>(wheeled->Shape);
    if (DistanceFrom(Pointer, number.Centre, view->Projection) > EditorUi::Px(kWheelReachDp))
        return InputConsumed::No;
    if (Now == Phase::Resting && !Begin(*wheeled, Phase::Wheeling))
        return InputConsumed::No;
    TurnWheel(number.Value, event.Delta, event.Modifiers.Shift);
    return InputConsumed::Yes;
}

InputConsumed ValueHandles::On(const KeyDownEvent& event, PointerCapture&)
{
    if (Now == Phase::Resting)
        return InputConsumed::No;
    if (event.Key == SDLK_ESCAPE)
    {
        Cancel();
        return InputConsumed::Yes;
    }
    if (Now == Phase::Wheeling)
        Finish();
    return InputConsumed::No;
}

InputConsumed ValueHandles::On(const FocusLostEvent&, PointerCapture&)
{
    Cancel();
    return InputConsumed::No;
}

bool ValueHandles::Begin(const ValueHandle& handle, Phase phase)
{
    std::unique_ptr<IValueEditTransaction<float>> edit = handle.BeginEdit();
    if (edit == nullptr)
        return false;
    Now = phase;
    Changing = { .Key = handle.Key, .Edit = std::move(edit), .Shown = std::nullopt };
    return true;
}

void ValueHandles::Show(float value)
{
    Changing.Shown = value;
    Changing.Edit->Preview(value);
}

void ValueHandles::DragTo(const PixelProjection& view, Vec2d pointer)
{
    const std::vector<ValueHandle> handles = Offered();
    if (const ValueHandle* handle = HandleKeyed(handles, Changing.Key))
        if (const std::optional<float> value = HandleValueAt(handle->Shape, view, pointer))
            Show(*value);
}

void ValueHandles::TurnWheel(float resting, float notches, bool fine)
{
    const float from = Changing.Shown.value_or(resting);
    const float step = std::max(std::abs(from) * (fine ? 0.01f : 0.1f), fine ? 0.001f : 0.01f);
    Show(std::max(0.0f, from + notches * step));
    FramesRested = 0;
}

void ValueHandles::Finish()
{
    const Change done = Rest();
    if (done.Edit == nullptr)
        return;
    if (done.Shown)
        done.Edit->Commit(*done.Shown);
    else
        done.Edit->Cancel();
}

void ValueHandles::Cancel()
{
    if (const Change dropped = Rest(); dropped.Edit != nullptr)
        dropped.Edit->Cancel();
}

ValueHandles::Change ValueHandles::Rest()
{
    if (Captured && Captured->HeldBySelf())
        Captured->Release();
    Captured.reset();
    Now = Phase::Resting;
    return std::exchange(Changing, {});
}
