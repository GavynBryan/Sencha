#include "map/BoxMapCanvas.h"

#include "map/BoxMapDrawing.h"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace
{
constexpr MapZoomLimits kZoom{ .Least = 0.25f, .Most = 2.0f };
// Left around a map that is framed whole.
constexpr float kMargin = 40.0f;
constexpr float kReach = 7.0f;
} // namespace

MapZoomLimits BoxMapCanvas::Zoom() const
{
    return { .Least = kZoom.Least * PixelScale, .Most = kZoom.Most * PixelScale };
}

void BoxMapCanvas::Show(BoxMap map, const Rect2d& ground, float pixelScale)
{
    Given = std::move(map);
    Ground = ground;
    PixelScale = pixelScale;
    LayOut();
    if (!WasFramed && !Given.Boxes.empty())
        FrameAll();
}

void BoxMapCanvas::FrameAll()
{
    const float margin = kMargin * PixelScale;
    const Rect2d area(Ground.Position + Vec2d(margin, margin), Ground.Size - Vec2d(margin, margin) * 2.0f);
    View = MapView::Framing(Laid.Bounds(), area, { .Least = Zoom().Least, .Most = PixelScale });
    WasFramed = area.Size.X > 0.0f && area.Size.Y > 0.0f;
}

void BoxMapCanvas::BringIntoView(std::string_view key)
{
    const auto box = std::ranges::find(Map.Boxes, key, &MapBox::Key);
    const auto arrow = std::ranges::find(Map.Arrows, key, &MapArrow::Key);
    if (box == Map.Boxes.end() && arrow == Map.Arrows.end())
        return;
    const Rect2d at = View.ToWindow(box != Map.Boxes.end()
                                        ? Laid.Boxes[static_cast<std::size_t>(box - Map.Boxes.begin())]
                                        : Laid.Labels[static_cast<std::size_t>(arrow - Map.Arrows.begin())]);
    // Its start is what is seen of one with no room.
    const auto into = [](float low, float high, float least, float most) {
        return std::max(least - low, std::min(0.0f, most - high));
    };
    const float margin = kMargin * PixelScale;
    View.Pan({ into(at.Min().X, at.Max().X, Ground.Min().X + margin, Ground.Max().X - margin),
               into(at.Min().Y, at.Max().Y, Ground.Min().Y + margin, Ground.Max().Y - margin) });
}

void BoxMapCanvas::Cancel()
{
    Pointer.Cancel();
    Pointer.Leave();
    LayOut();
}

void BoxMapCanvas::LayOut()
{
    Map = Given;
    Pointer.ShowDrag(Map);
    Laid = LayOutBoxMap(Map);
}

bool BoxMapCanvas::IsOnGround(const InputEvent& event) const
{
    return std::visit(
        [&](const auto& one) {
            using Event = std::remove_cvref_t<decltype(one)>;
            if constexpr (std::is_same_v<Event, PointerDownEvent> || std::is_same_v<Event, PointerMoveEvent>
                          || std::is_same_v<Event, WheelEvent>)
                return Ground.Contains(one.Position);
            else
                return true;
        },
        event);
}

BoxMapPointer::Took BoxMapCanvas::OnInput(const InputEvent& event)
{
    if (!Pointer.IsHeld() && !IsOnGround(event))
    {
        Pointer.Leave();
        return {};
    }
    BoxMapPointer::Took took = Pointer.Take(event, { .Map = Map, .Laid = Laid, .View = View, .Zoom = Zoom(),
                                                     .Reach = kReach * PixelScale });
    LayOut();
    return took;
}

MapDrawing BoxMapCanvas::Draw() const
{
    std::optional<std::size_t> hot;
    if (const std::optional<Vec2d> over = Pointer.Over(); over && Ground.Contains(*over))
        hot = MapBoxAt(Laid, View.ToMap(*over));
    return DrawBoxMap({ .Map = Map, .Laid = Laid, .View = View, .Ground = Ground, .Loose = Pointer.Loose(),
                        .Marquee = Pointer.Marquee(), .Hot = hot });
}
