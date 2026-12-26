#include "map/ArrowLabels.h"
#include "presenters/MapSurface.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>
#include <project/ProjectContentMount.h>
#include <render/ui/UiDrawFrame.h>
#include <ui/UiService.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

// The map's document over a real UI service: whatever a drawing holds is painted where it says.

namespace
{
class MapSurfaceTest : public ::testing::Test
{
protected:
    MapSurfaceTest()
        : Assets(Logging, Serializers, RuntimeAssets::ReferenceOnly{})
    {
        MountEditorContent(Assets, Logging);
        Ui = std::make_unique<UiService>(Logging, Assets.Assets, Assets.UiPackages, Assets.Fonts, nullptr, nullptr);
        Map = std::make_unique<MapSurface>(*Ui);
        Map->MoveTo(Ui->CreateSurface("test", RenderExtent{ 1280, 720 }));
    }
    ~MapSurfaceTest() override
    {
        Map.reset();
        Ui->Shutdown();
    }

    void Show(const std::optional<MapDrawing>& drawing)
    {
        for (int frame = 0; frame < 2; ++frame)
        {
            Map->Present(drawing);
            Ui->Update();
        }
        Ui->ExtractRender();
    }

    // Whether anything seen has a corner in `where`.
    [[nodiscard]] bool PaintsIn(const Rect2d& where) const
    {
        for (const UiDrawFrame& frame : Ui->Frames())
            for (const UiDrawCommand& command : frame.Commands)
                if (command.Geometry && command.ClipMask == UiClipMaskOp::None)
                    for (const UiVertex& vertex : command.Geometry->Vertices)
                        if (vertex.ColorSrgbPremultiplied[3] > 0 && where.Contains(vertex.Position + command.Translation))
                            return true;
        return false;
    }

    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets;
    std::unique_ptr<UiService> Ui;
    std::unique_ptr<MapSurface> Map;
};
} // namespace

TEST_F(MapSurfaceTest, EveryPartOfADrawingIsPaintedWhereItSaysAndNothingElseIs)
{
    const Rect2d plate(300.0f, 200.0f, 160.0f, 60.0f);
    const Rect2d title(700.0f, 200.0f, 160.0f, 20.0f);
    const Rect2d label(300.0f, 400.0f, 160.0f, 20.0f);
    const Rect2d dot(700.0f, 400.0f, 10.0f, 10.0f);
    const Rect2d line(600.0f, 500.0f, 200.0f, 20.0f);
    const auto around = [](const Rect2d& at) { return Rect2d(at.Min() - Vec2d(4.0f, 4.0f), at.Size + Vec2d(8.0f, 8.0f)); };

    MapDrawing drawing{ .Ground = Rect2d(200.0f, 100.0f, 900.0f, 500.0f), .Font = 14.0f };
    Show(drawing);
    for (const Rect2d& part : { plate, title, label, dot, line })
        EXPECT_FALSE(PaintsIn(around(part)));

    drawing.Plates = { { .Kind = MapMarkKind::Plate, .At = plate },
                       { .Kind = MapMarkKind::Title, .At = title, .Text = "Fight" } };
    drawing.Lines = { { .Points = { Vec2d(605.0f, 510.0f), Vec2d(795.0f, 510.0f) }, .Head = true } };
    drawing.Over = { { .Kind = MapMarkKind::Label, .At = label, .Text = "when it is over" },
                     { .Kind = MapMarkKind::Dot, .At = dot } };
    Show(drawing);
    for (const Rect2d& part : { plate, title, label, dot, line })
        EXPECT_TRUE(PaintsIn(around(part))) << part.Min().X << ", " << part.Min().Y;

    Show(std::nullopt);
    EXPECT_FALSE(PaintsIn(Rect2d(0.0f, 0.0f, 1280.0f, 720.0f)));
}

TEST_F(MapSurfaceTest, NoLineOfALabelIsCutByItsOwnRoom)
{
    // The widest letters there are, as the layout counts them.
    for (const std::string& label : { std::string("NO WAVE IS LEFT AND EVERY DOOR OPEN"), std::string(60, 'W'),
                                      std::string("a_name_that_goes_on_and_on_and_never_ends") })
    {
        const std::vector<std::string> lines = WrapMapLabel(label);
        const Rect2d first(300.0f, 400.0f, MapLabelSize(lines).X, MapBoxMetrics::kNote);
        MapDrawing drawing{ .Ground = Rect2d(200.0f, 100.0f, 900.0f, 500.0f), .Font = MapBoxMetrics::kFont };
        for (std::size_t i = 0; i < lines.size(); ++i)
            drawing.Over.push_back({ .Kind = MapMarkKind::Label,
                                     .At = Rect2d(first.Position + Vec2d(0.0f, first.Height() * static_cast<float>(i)), first.Size),
                                     .Text = lines[i] });
        Show(drawing);
        for (const MapMark& line : drawing.Over)
        {
            EXPECT_TRUE(PaintsIn(line.At)) << line.Text;
            EXPECT_FALSE(PaintsIn(Rect2d(line.At.Min() - Vec2d(8.0f, 0.0f), Vec2d(7.0f, line.At.Height())))) << line.Text;
            EXPECT_FALSE(PaintsIn(Rect2d(line.At.Max().X + 1.0f, line.At.Min().Y, 7.0f, line.At.Height()))) << line.Text;
        }
    }
}
