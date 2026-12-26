#include "presenters/MapSurface.h"

#include "map/BoxMapLayout.h"
#include "ui/DocumentLengths.h"

#include <ui/UiService.h>

#include <array>
#include <format>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
const UiModelPropertyId kLeft = UiPropertyIdAt(0);
const UiModelPropertyId kTop = UiPropertyIdAt(1);
const UiModelPropertyId kWidth = UiPropertyIdAt(2);
const UiModelPropertyId kHeight = UiPropertyIdAt(3);
const UiModelPropertyId kFont = UiPropertyIdAt(4);
const UiModelPropertyId kTitle = UiPropertyIdAt(5);
const UiModelPropertyId kNote = UiPropertyIdAt(6);
const UiModelRowsId kPlates = UiRowsIdAt(0);
const UiModelRowsId kLines = UiRowsIdAt(1);
const UiModelRowsId kOver = UiRowsIdAt(2);

// In widths of the line, which map.rcss makes 2dp.
constexpr float kArrowHead = MapBoxMetrics::kHead / 2.0f;

UiScreenDesc Describe()
{
    UiScreenDesc desc;
    desc.PackagePath = "asset://map.rml";
    desc.ModelName = "map";
    for (const char* length : { "ground_left", "ground_top", "ground_width", "ground_height", "font" })
        desc.Properties.push_back(UiModelProperty{ length, UiValue(std::string("0px")) });
    for (const char* text : { "title", "note" })
        desc.Properties.push_back(UiModelProperty{ text, UiValue(std::string{}) });
    desc.RowLists = { "plates", "lines", "over" };
    return desc;
}

// By their place in the enum, as the style sheet and the document call them.
constexpr std::array<std::string_view, 5> kToneNames = { "plain", "quiet", "live", "warned", "failed" };
constexpr std::array<std::string_view, 7> kKindNames = {
    "plate", "title", "text", "outlet", "label", "dot", "marquee",
};
static_assert(kToneNames.size() == static_cast<std::size_t>(MapTone::Failed) + 1);
static_assert(kKindNames.size() == static_cast<std::size_t>(MapMarkKind::Marquee) + 1);

std::string NameOf(MapTone tone)
{
    return std::string(kToneNames[static_cast<std::size_t>(tone)]);
}

std::vector<UiRow> RowsOf(std::span<const MapMark> marks, Vec2d corner)
{
    std::vector<UiRow> rows;
    for (const MapMark& mark : marks)
    {
        UiRow row{ mark.Text, std::string(kKindNames[static_cast<std::size_t>(mark.Kind)]), NameOf(mark.Tone) + (mark.Hot ? " hot" : "") };
        row.Selected = mark.Selected;
        const Vec2d at = mark.At.Min() - corner;
        row.Parts = { PixelLength(at.X), PixelLength(at.Y), PixelLength(mark.At.Width()),
                      PixelLength(mark.At.Height()) };
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<UiRow> RowsOf(std::span<const MapLine> lines, Vec2d corner)
{
    std::vector<UiRow> rows;
    for (const MapLine& line : lines)
    {
        std::vector<Vec2d> points;
        for (const Vec2d& point : line.Points)
            points.push_back(point - corner);
        UiRow row{ "", "", NameOf(line.Tone) };
        row.Selected = line.Lit;
        row.Parts = { LinePoints(points), std::format("{:.2f}", kArrowHead * line.Head) };
        rows.push_back(std::move(row));
    }
    return rows;
}
} // namespace

MapSurface::MapSurface(UiService& ui)
    : Ui(ui)
    , Screen(ui, Describe)
{
}

void MapSurface::Present(const std::optional<MapDrawing>& drawing)
{
    if (!drawing)
    {
        Screen.Close();
        return;
    }
    if (!Screen.Open())
        return;
    const UiScreenHandle screen = Screen.Handle();
    const Rect2d& ground = drawing->Ground;
    (void)Ui.SetValue(screen, kLeft, UiValue(PixelLength(ground.Min().X)));
    (void)Ui.SetValue(screen, kTop, UiValue(PixelLength(ground.Min().Y)));
    (void)Ui.SetValue(screen, kWidth, UiValue(PixelLength(ground.Width())));
    (void)Ui.SetValue(screen, kHeight, UiValue(PixelLength(ground.Height())));
    (void)Ui.SetValue(screen, kFont, UiValue(std::format("{:.2f}px", drawing->Font)));
    (void)Ui.SetValue(screen, kTitle, UiValue(drawing->Title));
    (void)Ui.SetValue(screen, kNote, UiValue(drawing->Note));
    (void)Ui.SetRows(screen, kPlates, RowsOf(std::span<const MapMark>(drawing->Plates), ground.Min()));
    (void)Ui.SetRows(screen, kLines, RowsOf(std::span<const MapLine>(drawing->Lines), ground.Min()));
    (void)Ui.SetRows(screen, kOver, RowsOf(std::span<const MapMark>(drawing->Over), ground.Min()));
}
