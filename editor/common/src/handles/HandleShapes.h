#pragma once

#include "render/EditorLineSegment.h"

#include <math/Vec.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

class PixelProjection;

// Each kind of handle is one number laid out in the world: where its knob
// stands, the lines that measure it, and the number a pointer means. Lengths
// are in metres and angles in degrees; axes are unit length.

// A length as a ring about a point, facing the view.
struct RadiusRing
{
    Vec3d Centre;
    float Value = 0.0f;
    float Smallest = 0.0f;

    [[nodiscard]] std::optional<Vec3d> Knob(const PixelProjection& view) const;
    void AppendStrokes(const PixelProjection& view, const Vec4& colour, std::vector<EditorLineSegment>& out) const;
    [[nodiscard]] std::optional<float> ValueAt(const PixelProjection& view, Vec2d pointer) const;
};

// How long the edges of an angle are drawn, in design pixels, where nothing says.
inline constexpr float kAngleEdgeDp = 96.0f;

// How far a shape reaches out from an axis, across the view.
struct AxisRadius
{
    Vec3d Centre;
    Vec3d Axis;
    float Value = 0.0f;
    float Smallest = 0.0f;

    [[nodiscard]] std::optional<Vec3d> Knob(const PixelProjection& view) const;
    void AppendStrokes(const PixelProjection& view, const Vec4& colour, std::vector<EditorLineSegment>& out) const;
    [[nodiscard]] std::optional<float> ValueAt(const PixelProjection& view, Vec2d pointer) const;
};

enum class FanMeasure : std::uint8_t
{
    AxisToEdge,
    EdgeToEdge,
};

// An angle about an axis, as the two edges it opens.
struct AngleFan
{
    Vec3d Apex;
    Vec3d Axis;
    // The direction the edges open in; none is whichever faces the view.
    std::optional<Vec3d> Across;
    // Metres; zero is a fixed size on screen.
    float EdgeLength = 0.0f;
    FanMeasure Measure = FanMeasure::AxisToEdge;
    // Which edge has the knob, 1 or -1.
    float Side = 1.0f;
    float Value = 0.0f;
    float Smallest = 1.0f;
    float Largest = 89.0f;

    [[nodiscard]] std::optional<Vec3d> Knob(const PixelProjection& view) const;
    void AppendStrokes(const PixelProjection& view, const Vec4& colour, std::vector<EditorLineSegment>& out) const;
    [[nodiscard]] std::optional<float> ValueAt(const PixelProjection& view, Vec2d pointer) const;
};

// A limit on a turn about `Axis`, measured from `Zero`, held to its own side of zero.
struct TurnLimit
{
    Vec3d Centre;
    Vec3d Axis;
    Vec3d Zero;
    float Side = 1.0f;
    float Value = 0.0f;
    // How far along the axis from `Centre` it is drawn, and how far out, in design pixels.
    float AlongAxisDp = 0.0f;
    float EdgeDp = kAngleEdgeDp;

    [[nodiscard]] std::optional<Vec3d> Knob(const PixelProjection& view) const;
    void AppendStrokes(const PixelProjection& view, const Vec4& colour, std::vector<EditorLineSegment>& out) const;
    [[nodiscard]] std::optional<float> ValueAt(const PixelProjection& view, Vec2d pointer) const;
};

// A turn about `Axis` from `Zero`, any way, laid out as a TurnLimit is.
struct AxisTurn
{
    Vec3d Centre;
    Vec3d Axis;
    Vec3d Zero;
    float Value = 0.0f;
    float AlongAxisDp = 0.0f;
    float EdgeDp = kAngleEdgeDp;

    [[nodiscard]] std::optional<Vec3d> Knob(const PixelProjection& view) const;
    void AppendStrokes(const PixelProjection& view, const Vec4& colour, std::vector<EditorLineSegment>& out) const;
    [[nodiscard]] std::optional<float> ValueAt(const PixelProjection& view, Vec2d pointer) const;
};

// A distance from `Origin` along `Axis`; a view straight down the axis has no knob for it.
struct AxisDistance
{
    Vec3d Origin;
    Vec3d Axis;
    float Value = 0.0f;
    float Smallest = 0.0f;
    float Largest = std::numeric_limits<float>::max();
    // How far off the axis the knob slides, in design pixels rather than metres.
    Vec3d KnobOffsetDp = {};

    [[nodiscard]] std::optional<Vec3d> Knob(const PixelProjection& view) const;
    void AppendStrokes(const PixelProjection& view, const Vec4& colour, std::vector<EditorLineSegment>& out) const;
    [[nodiscard]] std::optional<float> ValueAt(const PixelProjection& view, Vec2d pointer) const;
};

// A number with no place of its own, changed by the wheel over `Centre`.
struct WheeledNumber
{
    Vec3d Centre;
    float Value = 0.0f;
};

using HandleShape = std::variant<RadiusRing, AxisRadius, AngleFan, TurnLimit, AxisTurn, AxisDistance,
                                 WheeledNumber>;

[[nodiscard]] bool MeasuresAngle(const HandleShape& shape);
[[nodiscard]] std::optional<Vec3d> HandleKnobPoint(const HandleShape& shape, const PixelProjection& view);
void AppendHandleStrokes(const HandleShape& shape, const PixelProjection& view, const Vec4& colour,
                         std::vector<EditorLineSegment>& out);
[[nodiscard]] std::optional<float> HandleValueAt(const HandleShape& shape, const PixelProjection& view, Vec2d pointer);
[[nodiscard]] std::string HandleReadoutText(std::string_view label, const HandleShape& shape);
