#include "ui/WorldMapSurface.h"

#include "ui/DocumentLengths.h"

#include <ui/UiService.h>

#include <array>
#include <format>
#include <vector>

namespace
{
const UiModelPropertyId kGroundLeft = UiPropertyIdAt(0);
const UiModelPropertyId kGroundTop = UiPropertyIdAt(1);
const UiModelPropertyId kGroundWidth = UiPropertyIdAt(2);
const UiModelPropertyId kGroundHeight = UiPropertyIdAt(3);
const UiModelPropertyId kTitle = UiPropertyIdAt(4);
const UiModelPropertyId kNote = UiPropertyIdAt(5);
const UiModelPropertyId kCameraShown = UiPropertyIdAt(6);
const UiModelPropertyId kCameraLeft = UiPropertyIdAt(7);
const UiModelPropertyId kCameraTop = UiPropertyIdAt(8);
const UiModelRowsId kZones = UiRowsIdAt(0);
const UiModelRowsId kLinks = UiRowsIdAt(1);

// Where along a one-way link its arrow is: its ends are the middles of the zones, under their names.
constexpr float kArrowAlong = 0.7f;
// In widths of the line.
constexpr const char* kArrowHead = "6";

UiScreenDesc Describe()
{
    UiScreenDesc desc;
    desc.PackagePath = "asset://world_map.rml";
    desc.ModelName = "world_map";
    desc.Properties = {
        UiModelProperty{ "ground_left", UiValue(std::string("0px")) },
        UiModelProperty{ "ground_top", UiValue(std::string("0px")) },
        UiModelProperty{ "ground_width", UiValue(std::string("0px")) },
        UiModelProperty{ "ground_height", UiValue(std::string("0px")) },
        UiModelProperty{ "title", UiValue(std::string{}) },
        UiModelProperty{ "note", UiValue(std::string{}) },
        UiModelProperty{ "camera_shown", UiValue(false) },
        UiModelProperty{ "camera_left", UiValue(std::string("0px")) },
        UiModelProperty{ "camera_top", UiValue(std::string("0px")) },
    };
    desc.RowLists = { "zones", "links" };
    return desc;
}

const char* StateName(WorldMapZoneState state)
{
    switch (state)
    {
    case WorldMapZoneState::Focus: return "focus";
    case WorldMapZoneState::Open:  return "open";
    case WorldMapZoneState::Closed:
    default:                       return "closed";
    }
}

const char* StateText(WorldMapZoneState state)
{
    switch (state)
    {
    case WorldMapZoneState::Focus: return "editing";
    case WorldMapZoneState::Open:  return "open";
    case WorldMapZoneState::Closed:
    default:                       return "not loaded";
    }
}
} // namespace

WorldMapSurface::WorldMapSurface(UiService& ui)
    : Ui(ui)
    , Screen(ui, Describe)
{
}

void WorldMapSurface::Present(const WorldMap* map, const Rect2d& ground, const std::string& title,
                              std::optional<ZoneId> hot)
{
    if (map == nullptr)
    {
        Screen.Close();
        return;
    }
    if (!Screen.Open())
        return;
    const UiScreenHandle screen = Screen.Handle();
    (void)Ui.SetValue(screen, kGroundLeft, UiValue(PixelLength(ground.Min().X)));
    (void)Ui.SetValue(screen, kGroundTop, UiValue(PixelLength(ground.Min().Y)));
    (void)Ui.SetValue(screen, kGroundWidth, UiValue(PixelLength(ground.Width())));
    (void)Ui.SetValue(screen, kGroundHeight, UiValue(PixelLength(ground.Height())));
    (void)Ui.SetValue(screen, kTitle, UiValue(title));
    (void)Ui.SetValue(screen, kNote,
                      UiValue(map->Unplaced == 0 ? std::string{}
                                                 : std::format("{} zone{} without bounds not shown", map->Unplaced,
                                                               map->Unplaced == 1 ? "" : "s")));
    (void)Ui.SetValue(screen, kCameraShown, UiValue(map->Camera.has_value()));
    if (map->Camera.has_value())
    {
        (void)Ui.SetValue(screen, kCameraLeft, UiValue(PixelLength(map->Camera->X)));
        (void)Ui.SetValue(screen, kCameraTop, UiValue(PixelLength(map->Camera->Y)));
    }

    std::vector<UiRow> zones;
    for (const WorldMapZone& zone : map->Zones)
    {
        UiRow row{ zone.Name, StateName(zone.State), StateText(zone.State) };
        row.Selected = hot.has_value() && *hot == zone.Id;
        row.Parts = { PixelLength(zone.Plate.Min().X), PixelLength(zone.Plate.Min().Y), PixelLength(zone.Plate.Width()), PixelLength(zone.Plate.Height()),
                      zone.Here ? "here" : "", zone.Problem ? "problem" : "" };
        zones.push_back(std::move(row));
    }
    std::vector<UiRow> links;
    for (const WorldMapLink& link : map->Links)
    {
        UiRow row{ "", link.AToB && link.BToA ? "both" : "oneway",
                   link.Failed ? "failed" : link.Warned ? "warned" : "" };
        row.Parts = { LinePoints(std::array{ link.From, link.To }), "0" };
        links.push_back(row);
        if (link.AToB == link.BToA)
            continue;
        const Vec2d from = link.AToB ? link.From : link.To;
        const Vec2d to = link.AToB ? link.To : link.From;
        row.Parts = { LinePoints(std::array{ from, from + (to - from) * kArrowAlong }), kArrowHead };
        links.push_back(std::move(row));
    }
    (void)Ui.SetRows(screen, kZones, zones);
    (void)Ui.SetRows(screen, kLinks, links);
}
