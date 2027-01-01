#include "map/BoxMapPointer.h"

#include <SDL3/SDL_keycode.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{
Vec2d NearestGridPoint(Vec2d at)
{
    const auto snap = [](float along) { return std::round(along / MapBoxMetrics::kGrid) * MapBoxMetrics::kGrid; };
    return { snap(at.X), snap(at.Y) };
}

PointerEvent AsPointer(Vec2d at, ModifierFlags modifiers)
{
    return { .Position = at, .Modifiers = modifiers };
}

std::optional<std::string> KeyOfBoxAt(const BoxMapPointer::Shown& shown, Vec2d at)
{
    const std::optional<std::size_t> box = MapBoxAt(shown.Laid, at);
    return box ? std::optional(shown.Map.Boxes[*box].Key) : std::nullopt;
}
} // namespace

std::vector<std::string> SelectedAfter(const MapSelect& select, std::vector<std::string> selected)
{
    if (!select.Toggles)
        selected.clear();
    for (const std::vector<std::string>* picked : { &select.Boxes, &select.Arrows })
        for (const std::string& key : *picked)
            if (std::erase(selected, key) == 0)
                selected.push_back(key);
    return selected;
}

BoxMapPointer::Took BoxMapPointer::Take(const InputEvent& event, const Shown& shown)
{
    if (const auto* down = std::get_if<PointerDownEvent>(&event))
    {
        if (Is == Phase::Resting)
            Press(*down, shown);
        return { InputConsumed::Yes };
    }
    if (const auto* move = std::get_if<PointerMoveEvent>(&event))
    {
        Move(*move, shown);
        return { InputConsumed::Yes };
    }
    if (const auto* up = std::get_if<PointerUpEvent>(&event))
        return IsHeld() ? Took{ InputConsumed::Yes, Release(*up, shown) } : Took{};
    if (const auto* wheel = std::get_if<WheelEvent>(&event))
    {
        shown.View.Zoom(wheel->Position, wheel->Delta, shown.Zoom);
        return { InputConsumed::Yes };
    }
    const bool wasHeld = IsHeld();
    const auto* key = std::get_if<KeyDownEvent>(&event);
    const bool lostFocus = std::holds_alternative<FocusLostEvent>(event);
    if (lostFocus || (key != nullptr && key->Key == SDLK_ESCAPE))
        Cancel();
    if (lostFocus)
        Leave();
    // While something is held no key reaches anything else.
    return { wasHeld && !lostFocus ? InputConsumed::Yes : InputConsumed::No };
}

void BoxMapPointer::Cancel()
{
    Rest();
    Clicked.reset();
}

void BoxMapPointer::Rest()
{
    Is = Phase::Resting;
    Recognizer.Reset();
    Held = {};
    Starts.clear();
}

void BoxMapPointer::Press(const PointerDownEvent& down, const Shown& shown)
{
    Button = down.Button;
    LastSeen = down.Position;
    if (Button != MouseButton::Left)
    {
        Is = Phase::Panning;
        return;
    }
    Is = Phase::Pressed;
    Recognizer.Press(AsPointer(down.Position, down.Modifiers));
    From = At = shown.View.ToMap(down.Position);
    const MapHit hit = HitBoxMap(shown.Map, shown.Laid, From,
                                 { .Near = shown.Reach / shown.View.Scale, .Labels = shown.HasText });
    Held = { .Part = hit.Part, .Key = {}, .Outlet = {}, .Start = {},
             .Toggles = down.Modifiers.Ctrl || down.Modifiers.Shift };
    switch (hit.Part)
    {
    case MapPart::Ground: break;
    case MapPart::Outlet:
        if (hit.Outlet)
            Held.Outlet = shown.Map.Boxes[hit.Index].Outlets[*hit.Outlet].Key;
        Held.Start = MapOutletPoint(shown.Map.Boxes[hit.Index], shown.Laid.Boxes[hit.Index], hit.Outlet);
        Held.Key = shown.Map.Boxes[hit.Index].Key;
        break;
    case MapPart::Box: Held.Key = shown.Map.Boxes[hit.Index].Key; break;
    case MapPart::Arrow:
    case MapPart::ArrowEnd:
        Held.Key = shown.Map.Arrows[hit.Index].Key;
        Held.Start = shown.Laid.Arrows[hit.Index].front();
        break;
    }
    if (Clicked != Held.Opens())
        Recognizer.ForgetClick();
}

void BoxMapPointer::Move(const PointerMoveEvent& move, const Shown& shown)
{
    LastSeen = move.Position;
    if (Is == Phase::Panning)
        shown.View.Pan(move.Delta);
    At = shown.View.ToMap(move.Position);
    if (Is == Phase::Pressed
        && Recognizer.Move(AsPointer(move.Position, move.Modifiers)) == GestureRecognizer::Result::DragBegan)
        BeginDrag(shown);
}

void BoxMapPointer::BeginDrag(const Shown& shown)
{
    switch (Held.Part)
    {
    // An arrow gives nothing to drag but its end, so a drag across one marks boxes.
    case MapPart::Arrow:
    case MapPart::Ground: Is = Phase::Marking; return;
    case MapPart::Outlet: Is = Phase::Connecting; return;
    case MapPart::ArrowEnd: Is = Phase::Reconnecting; return;
    case MapPart::Box: break;
    }
    Is = Phase::Moving;
    const auto held = std::ranges::find(shown.Map.Boxes, Held.Key, &MapBox::Key);
    const bool withSelected = held != shown.Map.Boxes.end() && held->Selected;
    for (std::size_t i = 0; i < shown.Map.Boxes.size(); ++i)
        if (const MapBox& box = shown.Map.Boxes[i]; box.Key == Held.Key || (withSelected && box.Selected))
            Starts.push_back({ box.Key, shown.Laid.Boxes[i].Min() });
}

MapAsk BoxMapPointer::Release(const PointerUpEvent& up, const Shown& shown)
{
    if (up.Button != Button)
        return {};
    LastSeen = up.Position;
    At = shown.View.ToMap(up.Position);
    const GestureRecognizer::Result click = Recognizer.Release(AsPointer(up.Position, up.Modifiers));
    const bool wasClick = Is == Phase::Pressed;
    MapAsk asked = wasClick ? Click(click) : FinishDrag(Is, shown);
    Clicked = wasClick && !Held.Toggles ? std::optional(Held.Opens()) : std::nullopt;
    Rest();
    return asked;
}

MapAsk BoxMapPointer::Click(GestureRecognizer::Result click) const
{
    if (Held.Part == MapPart::Ground)
        return Held.Toggles ? MapAsk{} : MapSelect{};
    if (click == GestureRecognizer::Result::DoubleClicked && Held.Part != MapPart::Outlet && !Held.Toggles)
        return Held.Opens();
    if (Held.IsArrow())
        return MapSelect{ .Boxes = {}, .Arrows = { Held.Key }, .Toggles = Held.Toggles };
    return MapSelect{ .Boxes = { Held.Key }, .Arrows = {}, .Toggles = Held.Toggles };
}

MapAsk BoxMapPointer::FinishDrag(Phase finished, const Shown& shown) const
{
    switch (finished)
    {
    case Phase::Marking: return Marked(shown);
    case Phase::Connecting:
        return IsWhereItWasTaken(shown)
            ? MapAsk{}
            : MapAsk{ MapConnect{ Held.Key, Held.Outlet, KeyOfBoxAt(shown, At), NearestGridPoint(At) } };
    case Phase::Reconnecting: return Reconnected(shown);
    case Phase::Moving:
    {
        BoxMap moved = shown.Map;
        ShowDrag(moved);
        MapMove move;
        for (const MapMove::Place& start : Starts)
            if (const auto box = std::ranges::find(moved.Boxes, start.Box, &MapBox::Key);
                box != moved.Boxes.end() && *box->At != start.At)
                move.Places.push_back({ start.Box, *box->At });
        return move.Places.empty() ? MapAsk{} : MapAsk{ std::move(move) };
    }
    case Phase::Resting:
    case Phase::Pressed:
    case Phase::Panning: break;
    }
    return {};
}

bool BoxMapPointer::IsWhereItWasTaken(const Shown& shown) const
{
    return (At - From).Magnitude() <= shown.Reach / shown.View.Scale;
}

// An end let go where it was, or on the box it already leads to, asks for nothing.
MapAsk BoxMapPointer::Reconnected(const Shown& shown) const
{
    if (IsWhereItWasTaken(shown))
        return {};
    std::optional<std::string> to = KeyOfBoxAt(shown, At);
    const auto arrow = std::ranges::find(shown.Map.Arrows, Held.Key, &MapArrow::Key);
    if (arrow == shown.Map.Arrows.end() || to == shown.Map.Boxes[arrow->To].Key)
        return {};
    return MapReconnect{ Held.Key, std::move(to) };
}

MapAsk BoxMapPointer::Marked(const Shown& shown) const
{
    const Rect2d marquee = *Marquee();
    MapSelect select{ .Boxes = {}, .Arrows = {}, .Toggles = Held.Toggles };
    for (std::size_t i = 0; i < shown.Map.Boxes.size(); ++i)
        if (shown.Laid.Boxes[i].Overlaps(marquee))
            select.Boxes.push_back(shown.Map.Boxes[i].Key);
    return select;
}

void BoxMapPointer::ShowDrag(BoxMap& map) const
{
    if (Is != Phase::Moving)
        return;
    for (const MapMove::Place& start : Starts)
        if (const auto box = std::ranges::find(map.Boxes, start.Box, &MapBox::Key); box != map.Boxes.end())
            box->At = NearestGridPoint(start.At + At - From);
}

std::optional<BoxMapPointer::LooseArrow> BoxMapPointer::Loose() const
{
    if (Is == Phase::Connecting)
        return LooseArrow{ Held.Start, At };
    if (Is == Phase::Reconnecting)
        return LooseArrow{ Held.Start, At, Held.Key };
    return std::nullopt;
}

std::optional<Rect2d> BoxMapPointer::Marquee() const
{
    if (Is != Phase::Marking)
        return std::nullopt;
    return Rect2d::FromMinMax({ std::min(From.X, At.X), std::min(From.Y, At.Y) },
                              { std::max(From.X, At.X), std::max(From.Y, At.Y) });
}
