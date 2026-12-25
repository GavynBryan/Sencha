#include "map/BoxMapDrawing.h"

#include "map/ArrowRoute.h"

#include <algorithm>
#include <utility>

namespace
{
using Metrics = MapBoxMetrics;

// Below this many window pixels text is a smudge.
constexpr float kLeastFont = 5.0f;
constexpr float kDot = 8.0f;
constexpr float kLabelWidth = 160.0f;
// Nearer the box an arrow leaves than the one it reaches, where several often meet.
constexpr float kLabelAlong = 0.4f;

class BoxMapPainter
{
public:
    explicit BoxMapPainter(const BoxMapDrawingRequest& request)
        : Asked(request)
        , CanRead(Metrics::kFont * request.View.Scale >= kLeastFont)
    {
        Out.Ground = request.Ground;
        Out.Font = Metrics::kFont * request.View.Scale;
    }

    MapDrawing Paint()
    {
        for (std::size_t i = 0; i < Asked.Map.Boxes.size(); ++i)
            PaintBox(Asked.Map.Boxes[i], Asked.Laid.Boxes[i], Asked.Hot == i);
        for (std::size_t i = 0; i < Asked.Map.Arrows.size(); ++i)
            if (!Asked.Loose || Asked.Loose->Holds != Asked.Map.Arrows[i].Key)
                PaintArrow(Asked.Map.Arrows[i], Asked.Laid.Arrows[i]);
        if (Asked.Loose)
            AddLine(RouteToPoint(Asked.Loose->From, Asked.Loose->To), MapTone::Live, true);
        if (Asked.Marquee)
            Add(Out.Over, { .Kind = MapMarkKind::Marquee, .At = *Asked.Marquee });
        return std::move(Out);
    }

private:
    // `mark` is where it is on the map.
    void Add(std::vector<MapMark>& to, MapMark mark)
    {
        mark.At = Asked.View.ToWindow(mark.At);
        if (mark.At.Overlaps(Asked.Ground))
            to.push_back(std::move(mark));
    }

    void PaintBox(const MapBox& box, const Rect2d& at, bool hot)
    {
        Add(Out.Plates, { .Kind = MapMarkKind::Plate, .At = at, .Tone = box.Tone, .Lit = box.Selected || hot });
        float top = at.Min().Y;
        const auto row = [&](MapMarkKind kind, float height, const std::string& text, MapTone tone) {
            const Rect2d where(at.Min().X + Metrics::kPadding, top, at.Width() - 2.0f * Metrics::kPadding, height);
            top += height;
            if (CanRead)
                Add(Out.Plates, { .Kind = kind, .At = where, .Text = text, .Tone = tone });
        };
        row(MapMarkKind::Title, Metrics::kTitle, box.Title, MapTone::Plain);
        for (const MapNote& note : box.Notes)
            row(MapMarkKind::Text, Metrics::kNote, note.Text, note.Tone);
        for (const MapOutlet& outlet : box.Outlets)
            row(MapMarkKind::Outlet, Metrics::kOutlet, outlet.Label, MapTone::Plain);
        for (std::size_t i = 0; i < box.Outlets.size(); ++i)
            AddDot(MapOutletPoint(box, at, i));
        if (box.StartsArrows)
            AddDot(MapOutletPoint(box, at, std::nullopt));
    }

    void PaintArrow(const MapArrow& arrow, const std::vector<Vec2d>& route)
    {
        AddLine(route, arrow.Tone, arrow.Selected);
        if (!CanRead || arrow.Label.empty())
            return;
        const Rect2d at = Rect2d::FromCenterSize(PointAlongRoute(route, kLabelAlong), { kLabelWidth, Metrics::kNote });
        Add(Out.Over, { .Kind = MapMarkKind::Label, .At = at, .Text = arrow.Label, .Tone = arrow.Tone,
                        .Lit = arrow.Selected });
    }

    void AddDot(Vec2d at)
    {
        Add(Out.Over, { .Kind = MapMarkKind::Dot, .At = Rect2d::FromCenterSize(at, { kDot, kDot }) });
    }

    void AddLine(const std::vector<Vec2d>& route, MapTone tone, bool lit)
    {
        MapLine line{ .Points = {}, .Tone = tone, .Lit = lit, .Head = true };
        for (const Vec2d& point : route)
            line.Points.push_back(Asked.View.ToWindow(point));
        const auto [left, right] = std::ranges::minmax(line.Points, {}, &Vec2d::X);
        const auto [top, bottom] = std::ranges::minmax(line.Points, {}, &Vec2d::Y);
        if (Rect2d::FromMinMax({ left.X, top.Y }, { right.X, bottom.Y }).Intersects(Asked.Ground))
            Out.Lines.push_back(std::move(line));
    }

    const BoxMapDrawingRequest& Asked;
    bool CanRead;
    MapDrawing Out;
};
} // namespace

MapDrawing DrawBoxMap(const BoxMapDrawingRequest& request)
{
    return BoxMapPainter(request).Paint();
}
