#include "authoring/AnatomyHangDrag.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyDrawing.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnimationStageMarks.h"

#include "EditorTheme.h"
#include "ui/EditorUiStyle.h"

#include <SDL3/SDL_keycode.h>

#include <format>
#include <variant>

namespace
{
constexpr float kKnobDp = 5.0f;
constexpr float kReachDp = 12.0f;
constexpr float kLineWidth = 2.5f;
// How far beside a part that hangs from nothing its line's end waits.
constexpr float kLooseDp = 60.0f;
} // namespace

std::optional<Vec3d> AnatomyHangDrag::EndAtRest(const PosedCharacter& posed, const PixelProjection& view,
                                                std::size_t part, const Vec3d& from) const
{
    const std::int16_t held = Body.Reading().Body.Parts[part].HangsFrom;
    return held == kHangsFromNothing ? from + view.Right() * view.WorldSizeForPixels(from, EditorUi::Px(kLooseDp))
                                     : MiddleOfPart(posed, Body.Reading(), static_cast<std::size_t>(held));
}

void AnatomyHangDrag::Show(const PosedCharacter& posed, const PixelProjection& view, AnimationStageMarks& marks)
{
    Knob.reset();
    const AnatomyReading& reading = Body.Reading();
    const std::optional<std::size_t> part = Body.PickedPart();
    const std::optional<Vec3d> from = part ? MiddleOfPart(posed, reading, *part) : std::nullopt;
    if (!from || part == RootPart(reading.Body))
    {
        (void)Cancel();
        return;
    }
    if (IsHeld())
    {
        ShowHeld(posed, view, *part, *from, *Pointer, marks);
        return;
    }
    const std::optional<Vec3d> rest = EndAtRest(posed, view, *part, *from);
    const std::optional<ProjectedPoint> at = rest ? view.WorldToPixel(*rest) : std::nullopt;
    if (!at)
        return;
    Knob = at->Pixel;
    const bool hot = Pointer && (*Pointer - at->Pixel).Magnitude() <= EditorUi::Px(kReachDp);
    marks.Dots.push_back({ .Centre = at->Pixel, .Radius = EditorUi::Px(kKnobDp), .Selected = hot });
    if (reading.Body.Parts[*part].HangsFrom == kHangsFromNothing)
        marks.Strokes.push_back({ *from, *rest, EditorTheme::AnatomyPickedEdge, kLineWidth });
    if (hot)
        marks.Labels.push_back({ .At = at->Pixel, .Text = "Drag onto the part it hangs from" });
}

void AnatomyHangDrag::ShowHeld(const PosedCharacter& posed, const PixelProjection& view, std::size_t part,
                               const Vec3d& from, Vec2d pointer, AnimationStageMarks& marks)
{
    const Ray3d ray = view.RayThroughPixel(pointer);
    const float along = (from - ray.Origin).Dot(view.Forward()) / ray.Direction.Dot(view.Forward());
    marks.Strokes.push_back({ from, ray.Origin + ray.Direction * along, EditorTheme::AnatomyPickedEdge, kLineWidth });
    marks.Dots.push_back({ .Centre = pointer, .Radius = EditorUi::Px(kKnobDp), .Selected = true });
    Over = OtherPartUnder(posed, Body.Reading(), ray, part);
    if (!Over)
        return;
    const std::string onto = SpokenPartName(Body.Reading().Body.Parts[*Over].Name);
    const bool can = CanHold(part, *Over);
    marks.Labels.push_back({ .At = pointer,
                             .Text = can ? std::format("Hang it from the {}", onto)
                                         : std::format("The {} hangs from this part", onto),
                             .Warns = !can });
}

bool AnatomyHangDrag::CanHold(std::size_t part, std::size_t onto) const
{
    return !HangsUnder(Body.Reading().Body, onto, part);
}

InputConsumed AnatomyHangDrag::OnInput(const InputEvent& event, PointerCapture& capture)
{
    if (const auto* move = std::get_if<PointerMoveEvent>(&event))
        Pointer = move->Position;
    if (IsHeld())
        return OnInputHeld(event);
    const auto* down = std::get_if<PointerDownEvent>(&event);
    if (down == nullptr || down->Button != MouseButton::Left || !Knob
        || (down->Position - *Knob).Magnitude() > EditorUi::Px(kReachDp))
        return InputConsumed::No;
    Now = Phase::Held;
    Pointer = down->Position;
    Over.reset();
    capture.Acquire(PointerCaptureKind::Exclusive);
    Captured.emplace(capture);
    return InputConsumed::Yes;
}

void AnatomyHangDrag::PointerLeft()
{
    if (!IsHeld())
        Pointer.reset();
}

InputConsumed AnatomyHangDrag::OnInputHeld(const InputEvent& event)
{
    if (std::holds_alternative<FocusLostEvent>(event))
    {
        Rest();
        return InputConsumed::No;
    }
    if (const auto* key = std::get_if<KeyDownEvent>(&event))
        return key->Key == SDLK_ESCAPE && Cancel() ? InputConsumed::Yes : InputConsumed::No;
    if (const auto* up = std::get_if<PointerUpEvent>(&event); up != nullptr && up->Button == MouseButton::Left)
        Drop();
    return InputConsumed::Yes;
}

void AnatomyHangDrag::Drop()
{
    const std::optional<std::size_t> part = Body.PickedPart();
    const std::optional<std::size_t> onto = Over;
    Rest();
    if (part && onto && CanHold(*part, *onto))
        (void)Body.Editing.Step(HangPart(Body.Character(), Body.Reading(), *part, *onto, Body.Sides));
}

bool AnatomyHangDrag::Cancel()
{
    const bool was = IsHeld();
    Rest();
    return was;
}

void AnatomyHangDrag::Rest()
{
    if (Captured && Captured->HeldBySelf())
        Captured->Release();
    Captured.reset();
    Over.reset();
    Now = Phase::Resting;
}
