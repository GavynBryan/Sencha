#include "workspace/WorldMapDrawing.h"

#include <format>
#include <utility>
#include <vector>

namespace
{
constexpr float kFont = 11.0f;
constexpr float kTextHeight = 14.0f;
constexpr Vec2d kInset{ 6.0f, 4.0f };
constexpr float kCameraDot = 10.0f;
// Where along a one-way link its arrow is: its ends are the middles of the zones, under their names.
constexpr float kArrowAlong = 0.7f;

MapTone ToneOf(const WorldMapZone& zone)
{
    if (zone.Problem)
        return MapTone::Failed;
    switch (zone.State)
    {
    case WorldMapZoneState::Focus: return MapTone::Live;
    case WorldMapZoneState::Closed: return MapTone::Quiet;
    case WorldMapZoneState::Open: break;
    }
    return MapTone::Plain;
}

MapNote StateNote(WorldMapZoneState state)
{
    switch (state)
    {
    case WorldMapZoneState::Focus: return { "editing", MapTone::Quiet };
    case WorldMapZoneState::Open: return { "open", MapTone::Quiet };
    case WorldMapZoneState::Closed: break;
    }
    return { "not loaded", MapTone::Quiet };
}

void DrawZone(const WorldMapZone& zone, float pixelScale, bool hot, std::vector<MapMark>& out)
{
    out.push_back({ .Kind = MapMarkKind::Plate, .At = zone.Plate, .Tone = ToneOf(zone), .Hot = hot });
    const MapTone named = zone.State == WorldMapZoneState::Closed ? MapTone::Quiet : MapTone::Plain;
    std::vector<MapNote> notes = { { zone.Name, named }, StateNote(zone.State) };
    if (zone.Here)
        notes.push_back({ "camera", MapTone::Live });
    if (zone.Problem)
        notes.push_back({ "has problems", MapTone::Warned });
    Rect2d row(zone.Plate.Min() + kInset * pixelScale,
               { zone.Plate.Width() - 2.0f * kInset.X * pixelScale, kTextHeight * pixelScale });
    for (const MapNote& note : notes)
    {
        if (row.Size.X <= 0.0f || row.Max().Y > zone.Plate.Max().Y)
            return;
        out.push_back({ .Kind = &note == notes.data() ? MapMarkKind::Title : MapMarkKind::Text,
                        .At = row,
                        .Text = note.Text,
                        .Tone = note.Tone });
        row.Position.Y += row.Height();
    }
}

void DrawLink(const WorldMapLink& link, std::vector<MapLine>& out)
{
    const bool oneWay = link.AToB != link.BToA;
    const MapTone tone = link.Failed ? MapTone::Failed
                       : link.Warned ? MapTone::Warned
                       : oneWay      ? MapTone::Live
                                     : MapTone::Plain;
    if (!oneWay)
    {
        out.push_back({ .Points = { link.From, link.To }, .Tone = tone });
        return;
    }
    const Vec2d from = link.AToB ? link.From : link.To;
    const Vec2d to = link.AToB ? link.To : link.From;
    const Vec2d tip = from + (to - from) * kArrowAlong;
    out.push_back({ .Points = { from, tip }, .Tone = tone, .Head = 1.0f });
    out.push_back({ .Points = { tip, to }, .Tone = tone });
}
} // namespace

MapDrawing DrawWorldMap(const WorldMap& map, const Rect2d& ground, float pixelScale, std::string title,
                        std::optional<ZoneId> hot)
{
    MapDrawing drawing{ .Ground = ground, .Title = std::move(title), .Font = kFont * pixelScale };
    if (map.Unplaced > 0)
        drawing.Note = std::format("{} zone{} without bounds not shown", map.Unplaced, map.Unplaced == 1 ? "" : "s");
    for (const WorldMapZone& zone : map.Zones)
        DrawZone(zone, pixelScale, hot == zone.Id, drawing.Plates);
    for (const WorldMapLink& link : map.Links)
        DrawLink(link, drawing.Lines);
    if (map.Camera)
        drawing.Over.push_back({ .Kind = MapMarkKind::Dot,
                                 .At = Rect2d::FromCenterSize(*map.Camera, Vec2d(kCameraDot, kCameraDot) * pixelScale),
                                 .Tone = MapTone::Live });
    return drawing;
}
