#include "map/BoxMapDrawing.h"

#include "map/ArrowRoute.h"

#include <algorithm>
#include <utility>

namespace
{
using Metrics = MapBoxMetrics;

constexpr float kDot = 8.0f;

class BoxMapPainter
{
public:
    explicit BoxMapPainter(const BoxMapDrawingRequest& request)
        : Asked(request)
        , Head(std::min(1.0f, Metrics::kShortestEnd * request.View.Scale / (Metrics::kHead * request.PixelScale)))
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
                PaintArrow(i);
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
        Add(Out.Plates, { .Kind = MapMarkKind::Plate, .At = at, .Tone = box.Tone, .Selected = box.Selected, .Hot = hot });
        float top = at.Min().Y;
        const auto row = [&](MapMarkKind kind, float height, const std::string& text, MapTone tone) {
            const Rect2d where(at.Min().X + Metrics::kPadding, top, at.Width() - 2.0f * Metrics::kPadding, height);
            top += height;
            if (Asked.HasText)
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

    void PaintArrow(std::size_t index)
    {
        const MapArrow& arrow = Asked.Map.Arrows[index];
        AddLine(Asked.Laid.Arrows[index], arrow.Tone, arrow.Selected);
        if (!Asked.HasText || arrow.Label.empty())
            return;
        const Rect2d& at = Asked.Laid.Labels[index];
        float top = at.Min().Y;
        for (const std::string& line : Asked.Laid.LabelLines[index])
        {
            Add(Out.Over, { .Kind = MapMarkKind::Label, .At = Rect2d(at.Min().X, top, at.Width(), Metrics::kNote),
                            .Text = line, .Tone = arrow.Tone, .Selected = arrow.Selected });
            top += Metrics::kNote;
        }
    }

    void AddDot(Vec2d at)
    {
        Add(Out.Over, { .Kind = MapMarkKind::Dot, .At = Rect2d::FromCenterSize(at, { kDot, kDot }) });
    }

    void AddLine(const std::vector<Vec2d>& route, MapTone tone, bool lit)
    {
        MapLine line{ .Points = {}, .Tone = tone, .Lit = lit, .Head = Head };
        for (const Vec2d& point : route)
            line.Points.push_back(Asked.View.ToWindow(point));
        const auto [left, right] = std::ranges::minmax(line.Points, {}, &Vec2d::X);
        const auto [top, bottom] = std::ranges::minmax(line.Points, {}, &Vec2d::Y);
        if (Rect2d::FromMinMax({ left.X, top.Y }, { right.X, bottom.Y }).Intersects(Asked.Ground))
            Out.Lines.push_back(std::move(line));
    }

    const BoxMapDrawingRequest& Asked;
    float Head;
    MapDrawing Out;
};
} // namespace

MapDrawing DrawBoxMap(const BoxMapDrawingRequest& request)
{
    return BoxMapPainter(request).Paint();
}
