#include "presenters/CurveLanes.h"

#include "properties/ColorValue.h"
#include "ui/DocumentLengths.h"

#include <ui/UiService.h>

#include <algorithm>
#include <format>

namespace
{
const UiModelRowsId kLanes = UiRowsIdAt(0);
const UiModelRowsId kBars = UiRowsIdAt(1);
const UiModelRowsId kCells = UiRowsIdAt(2);
const UiModelRowsId kKeys = UiRowsIdAt(3);

constexpr float kKeyDiameter = 10.0f;

UiScreenDesc Describe()
{
    UiScreenDesc desc;
    desc.PackagePath = "asset://curve_lanes.rml";
    desc.ModelName = "curve_lanes";
    desc.RowLists = { "lanes", "bars", "cells", "keys" };
    return desc;
}

std::vector<std::string> Box(const Rect2d& box)
{
    return { PixelLength(box.Min().X), PixelLength(box.Min().Y), PixelLength(box.Width()), PixelLength(box.Height()) };
}

std::string RangeText(const CurveFrame& frame)
{
    return std::format("{:.3g} to {:.3g}", frame.Low, frame.High);
}
} // namespace

CurveLanes::CurveLanes(UiService& ui)
    : Ui(ui)
    , Screen(ui, Describe)
{
}

void CurveLanes::Show(std::span<const CurveLaneView> lanes)
{
    Showing = true;
    if (!Screen.Open())
        return;
    std::vector<UiRow> laneRows;
    std::vector<UiRow> bars;
    std::vector<UiRow> cells;
    std::vector<UiRow> keys;
    for (const CurveLaneView& lane : lanes)
    {
        const Rect2d& region = lane.Frame.Region;
        UiRow row{ lane.Caption, "", lane.Values.empty() ? std::string{} : RangeText(lane.Frame) };
        row.Parts = Box(region);
        laneRows.push_back(std::move(row));

        const std::size_t columns = std::max(lane.Values.size(), lane.Colors.size());
        const float width = columns > 0 ? region.Width() / static_cast<float>(columns) : 0.0f;
        for (std::size_t column = 0; column < lane.Values.size(); ++column)
        {
            const float top = std::clamp(CurvePointOf(lane.Frame, 0.0f, lane.Values[column]).Y, region.Min().Y,
                                         region.Max().Y);
            UiRow bar;
            bar.Parts = Box(Rect2d(Vec2d(region.Min().X + width * static_cast<float>(column), top),
                                   Vec2d(width, region.Max().Y - top)));
            bars.push_back(std::move(bar));
        }
        for (std::size_t column = 0; column < lane.Colors.size(); ++column)
        {
            const Vec3d& color = lane.Colors[column];
            UiRow cell;
            cell.Parts = Box(Rect2d(Vec2d(region.Min().X + width * static_cast<float>(column), region.Min().Y),
                                    Vec2d(width, region.Height())));
            cell.Parts.push_back(ColorSwatch({ color.X, color.Y, color.Z }));
            cells.push_back(std::move(cell));
        }
        for (std::size_t index = 0; index < lane.Keys.size(); ++index)
        {
            const Vec2d corner = lane.Keys[index] - Vec2d(kKeyDiameter * 0.5f, kKeyDiameter * 0.5f);
            UiRow key;
            key.Selected = lane.Selected == index;
            key.Parts = { PixelLength(corner.X), PixelLength(corner.Y), PixelLength(kKeyDiameter) };
            keys.push_back(std::move(key));
        }
    }
    const UiScreenHandle screen = Screen.Handle();
    (void)Ui.SetRows(screen, kLanes, laneRows);
    (void)Ui.SetRows(screen, kBars, bars);
    (void)Ui.SetRows(screen, kCells, cells);
    (void)Ui.SetRows(screen, kKeys, keys);
}

void CurveLanes::Hide()
{
    Showing = false;
    Screen.Close();
}
