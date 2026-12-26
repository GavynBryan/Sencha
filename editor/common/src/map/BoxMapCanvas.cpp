#include "map/BoxMapCanvas.h"

#include "map/BoxMapDrawing.h"

#include <type_traits>
#include <utility>

namespace
{
constexpr MapZoomLimits kZoom{ .Least = 0.25f, .Most = 2.0f };
// Left around a framed map.
constexpr float kMargin = 40.0f;
constexpr float kReach = 7.0f;
} // namespace

MapZoomLimits BoxMapCanvas::Zoom() const
{
    return { .Least = kZoom.Least * PixelScale, .Most = kZoom.Most * PixelScale };
}

void BoxMapCanvas::Show(BoxMap map, const Rect2d& ground, float pixelScale)
{
    View.Refine(pixelScale / PixelScale);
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
    View = MapView::Framing(Laid.Bounds(), area, { .Least = MapBoxMetrics::kLeastFramedScale * PixelScale, .Most = PixelScale });
    WasFramed = area.Size.X > 0.0f && area.Size.Y > 0.0f;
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
    const bool wereMoving = Pointer.IsMovingBoxes();
    BoxMapPointer::Took took = Pointer.Take(event, { .Map = Map, .Laid = Laid, .View = View, .Zoom = Zoom(),
                                                     .Reach = kReach * PixelScale, .HasText = HasText() });
    if (wereMoving || Pointer.IsMovingBoxes())
        LayOut();
    return took;
}

MapDrawing BoxMapCanvas::Draw() const
{
    std::optional<std::size_t> hot;
    if (const std::optional<Vec2d> over = Pointer.Over(); over && Ground.Contains(*over))
        hot = MapBoxAt(Laid, View.ToMap(*over));
    return DrawBoxMap({ .Map = Map, .Laid = Laid, .View = View, .Ground = Ground, .PixelScale = PixelScale,
                        .HasText = HasText(), .Loose = Pointer.Loose(),
                        .Marquee = Pointer.Marquee(), .Hot = hot });
}
