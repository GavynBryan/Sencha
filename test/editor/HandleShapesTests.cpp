// Each kind of handle, by the one property a drag rests on: the pointer on the
// knob means the value the knob stands for, from any view that shows one.

#include "handles/HandleShapes.h"
#include "viewport/EditorViewport.h"
#include "viewport/OrbitCamera.h"
#include "viewport/PixelProjection.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace
{
constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;
const Vec3d kAt(1.0f, 2.0f, -3.0f);

PixelProjection Looking(float yaw, float pitch)
{
    OrbitCamera camera;
    camera.Target = kAt;
    camera.Yaw = yaw;
    camera.Pitch = pitch;
    camera.Distance = 8.0f;
    return PixelProjection(camera.BuildRenderData(1.5f), Rect2d(30.0f, 20.0f, 900.0f, 600.0f));
}

std::vector<PixelProjection> Views()
{
    return { Looking(0.0f, 0.0f), Looking(kQuarterTurn, 0.1f), Looking(0.6f, 0.4f), Looking(2.4f, -0.7f),
             Looking(0.0f, 1.4f) };
}

float ValueOf(const HandleShape& shape)
{
    return std::visit([](const auto& kind) { return kind.Value; }, shape);
}
} // namespace

TEST(HandleShapes, ThePointerOnAKnobMeansTheValueItStandsFor)
{
    const Vec3d up = Vec3d::Up();
    const Vec3d right = Vec3d::Right();
    const Vec3d leaning = Vec3d(1.0f, 2.0f, 0.5f).Normalized();
    const HandleShape shapes[] = {
        RadiusRing{ .Centre = kAt, .Value = 1.5f },
        AxisRadius{ .Centre = kAt, .Axis = leaning, .Value = 0.4f },
        AngleFan{ .Apex = kAt, .Axis = Vec3d::Forward(), .Across = std::nullopt, .EdgeLength = 2.0f, .Value = 35.0f },
        AngleFan{ .Apex = kAt, .Axis = leaning, .Across = std::nullopt, .Side = -1.0f, .Value = 70.0f },
        AngleFan{ .Apex = kAt, .Axis = Vec3d::Forward(), .Across = up, .Measure = FanMeasure::EdgeToEdge,
                  .Value = 60.0f, .Largest = 179.0f },
        AngleFan{ .Apex = kAt, .Axis = up, .Across = std::nullopt, .EdgeLength = 0.5f, .Value = 130.0f,
                  .Largest = 180.0f },
        TurnLimit{ .Centre = kAt, .Axis = up, .Zero = right, .Value = 110.0f },
        TurnLimit{ .Centre = kAt, .Axis = leaning, .Zero = leaning.Cross(up).Normalized(), .Side = -1.0f, .Value = -40.0f },
        TurnLimit{ .Centre = kAt, .Axis = up, .Zero = right, .Value = 50.0f, .AlongAxisDp = 120.0f, .EdgeDp = 40.0f },
        AxisTurn{ .Centre = kAt, .Axis = up, .Zero = right, .Value = -110.0f, .AlongAxisDp = 120.0f, .EdgeDp = 60.0f },
        AxisDistance{ .Origin = kAt, .Axis = leaning, .Value = 1.2f },
        AxisDistance{ .Origin = kAt, .Axis = up, .Value = -0.7f, .Smallest = -5.0f, .Largest = 0.0f,
                      .KnobOffsetDp = right * -28.0f },
    };
    const std::vector<PixelProjection> views = Views();
    for (std::size_t s = 0; s < std::size(shapes); ++s)
    {
        int read = 0;
        for (std::size_t v = 0; v < views.size(); ++v)
        {
            SCOPED_TRACE("shape " + std::to_string(s) + " in view " + std::to_string(v));
            const std::optional<Vec3d> knob = HandleKnobPoint(shapes[s], views[v]);
            if (!knob)
                continue;
            const std::optional<float> value =
                HandleValueAt(shapes[s], views[v], views[v].WorldToPixel(*knob)->Pixel);
            // A turn seen along its own plane has no crossing to read.
            if (!value)
            {
                EXPECT_TRUE(std::holds_alternative<TurnLimit>(shapes[s]) || std::holds_alternative<AxisTurn>(shapes[s]));
                continue;
            }
            ++read;
            EXPECT_NEAR(*value, ValueOf(shapes[s]), std::abs(ValueOf(shapes[s])) * 0.03f);
            std::vector<EditorLineSegment> strokes;
            AppendHandleStrokes(shapes[s], views[v], Vec4{}, strokes);
            EXPECT_FALSE(strokes.empty());
        }
        EXPECT_GE(read, 3) << "shape " << s << " can be dragged in most views";
    }
}

TEST(HandleShapes, AConeLookedDownIntoComesBackFromFlatTheWayItWent)
{
    EditorViewport top;
    top.ApplyOrientation(ViewportOrientation::Top);
    top.RegionMin = Vec2d(0.0f, 0.0f);
    top.RegionMax = Vec2d(800.0f, 600.0f);
    const PixelProjection view = top.Projection();
    // Which side of flat the arithmetic lands on changes with the height.
    for (int place = 0; place < 40; ++place)
    {
        SCOPED_TRACE(place);
        const Vec3d apex(0.4f, 0.137f * static_cast<float>(place), -0.3f);
        AngleFan lean{ .Apex = apex, .Axis = Vec3d::Up(), .Across = std::nullopt, .EdgeLength = 1.0f, .Value = 60.0f,
                       .Largest = 180.0f };
        const auto dragTo = [&](float fromApex) {
            lean.Value = *lean.ValueAt(view, view.WorldToPixel(apex + view.Right() * fromApex)->Pixel);
        };
        dragTo(1.5f);
        ASSERT_NEAR(lean.Value, 90.0f, 0.1f) << "past the rim is as flat as it goes";
        dragTo(0.5f);
        EXPECT_NEAR(lean.Value, 30.0f, 1.0f);
    }
}

TEST(HandleShapes, AConesTwoAnglesInPlanesOfTheirOwnAreSetApart)
{
    const PixelProjection front = Looking(0.0f, 0.0f);
    const auto edge = [&](const Vec3d& across, float value) {
        return HandleShape(AngleFan{ .Apex = kAt, .Axis = -front.Forward(), .Across = across, .EdgeLength = 1.0f,
                                     .Value = value, .Largest = 180.0f });
    };
    // Looking down into it: a pointer up the screen changes the height and not the width.
    const Vec2d raised = front.WorldToPixel(kAt + front.Up() * 0.8f + front.Right() * 0.5f)->Pixel;
    EXPECT_GT(*HandleValueAt(edge(front.Up(), 20.0f), front, raised), 50.0f);
    EXPECT_GT(*HandleValueAt(edge(front.Up(), 20.0f), front, raised),
              *HandleValueAt(edge(front.Right(), 20.0f), front, raised));
}

TEST(HandleShapes, AValueIsHeldToWhatItCanBe)
{
    const PixelProjection view = Looking(0.0f, 0.0f);
    const auto at = [&](const HandleShape& shape, const Vec3d& offset) {
        return *HandleValueAt(shape, view, view.WorldToPixel(kAt + offset)->Pixel);
    };
    EXPECT_FLOAT_EQ(at(RadiusRing{ .Centre = kAt, .Value = 1.0f, .Smallest = 0.1f }, Vec3d{}), 0.1f);
    EXPECT_FLOAT_EQ(at(AxisRadius{ .Centre = kAt, .Axis = Vec3d::Up(), .Value = 1.0f, .Smallest = 0.1f }, Vec3d::Up()),
                    0.1f);
    const AxisDistance capped{ .Origin = kAt, .Axis = Vec3d::Up(), .Value = 1.0f, .Smallest = 0.5f, .Largest = 2.0f };
    EXPECT_FLOAT_EQ(at(capped, Vec3d::Up() * -1.0f), 0.5f);
    EXPECT_FLOAT_EQ(at(capped, Vec3d::Up() * 2.6f), 2.0f);
}

TEST(HandleShapes, AnAxisSeenEndOnHasNoKnobToDragAlongIt)
{
    const PixelProjection view = Looking(0.0f, 0.0f);
    EXPECT_FALSE(HandleKnobPoint(AxisDistance{ .Origin = kAt, .Axis = view.Forward(), .Value = 1.0f }, view));
    EXPECT_TRUE(HandleKnobPoint(AxisDistance{ .Origin = kAt, .Axis = view.Up(), .Value = 1.0f }, view));
    EXPECT_FALSE(HandleKnobPoint(WheeledNumber{ .Centre = kAt, .Value = 1.0f }, view)) << "the wheel changes it";
}

TEST(HandleShapes, AnAngleReadsInDegreesAndALengthDoesNot)
{
    EXPECT_EQ(HandleReadoutText("Lean", AngleFan{ .Apex = {}, .Axis = {}, .Across = std::nullopt, .Value = 45.0f }),
              "Lean  45.0\xC2\xB0");
    EXPECT_EQ(HandleReadoutText("Radius", RadiusRing{ .Centre = {}, .Value = 0.5f }), "Radius  0.50");
}
