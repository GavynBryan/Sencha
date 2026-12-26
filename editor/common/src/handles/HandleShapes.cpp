#include "handles/HandleShapes.h"

#include "handles/GizmoMath.h"
#include "render/LineShapes.h"
#include "ui/EditorUiStyle.h"
#include "viewport/PixelProjection.h"

#include <math/Angle.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <cmath>
#include <concepts>
#include <format>
#include <numbers>

namespace
{
constexpr float kStrokePixels = 1.0f;
constexpr int kRingSegments = 64;
constexpr float kFullTurn = 2.0f * std::numbers::pi_v<float>;
// Where a fan's arc sits along its edges.
constexpr float kArcAlongEdge = 0.35f;
// A lower limit's knob stands nearer than an upper one's, so two at zero are both in reach.
constexpr float kLowerTurnReach = 0.75f;
// The sine of the least angle at which a view of a plane, or of an axis, can be dragged in.
constexpr float kLeastTilt = 0.25f;
constexpr float kOutlineSlack = 1e-3f;

template <typename Shape>
concept HasKnob = requires(const Shape& shape, const PixelProjection& view) { shape.Knob(view); };

template <typename Shape>
concept MeasuresAnAngle = std::same_as<Shape, AngleFan> || std::same_as<Shape, TurnLimit>
                         || std::same_as<Shape, AxisTurn>;

Vec3d AcrossTheView(const Vec3d& axis, const PixelProjection& view)
{
    return UnitOr(axis.Cross(view.Forward()), view.Right());
}

bool SeenEndOn(const Vec3d& axis, const PixelProjection& view)
{
    return axis.Cross(view.Forward()).Magnitude() < kLeastTilt;
}

float MetresOf(float designPixels, const Vec3d& at, const PixelProjection& view)
{
    return view.WorldSizeForPixels(at, EditorUi::Px(designPixels));
}

Vec3d MiddleOfTurn(const auto& turn, const PixelProjection& view)
{
    return turn.Centre + turn.Axis * MetresOf(turn.AlongAxisDp, turn.Centre, view);
}

Vec3d KnobOfTurn(const auto& turn, float reachDp, const PixelProjection& view)
{
    const float radians = ToRadians(turn.Value);
    return MiddleOfTurn(turn, view)
         + (turn.Zero * std::cos(radians) + turn.Axis.Cross(turn.Zero) * std::sin(radians))
               * MetresOf(reachDp, turn.Centre, view);
}

// In degrees, from minus half a turn to half a turn.
std::optional<float> TurnUnder(const auto& turn, const PixelProjection& view, Vec2d pointer)
{
    const std::optional<double> radians = GizmoMath::AngleOnPlane(view.RayThroughPixel(pointer), MiddleOfTurn(turn, view),
                                                                  turn.Axis, turn.Zero, turn.Axis.Cross(turn.Zero));
    return radians ? std::optional(ToDegrees(static_cast<float>(*radians))) : std::nullopt;
}

// Where the line an AxisDistance's knob slides along starts.
Vec3d SlideOrigin(const AxisDistance& slide, const PixelProjection& view)
{
    return slide.Origin + slide.KnobOffsetDp * MetresOf(1.0f, slide.Origin, view);
}

// An AngleFan as one view draws it.
struct OpenedFan
{
    Vec3d Apex;
    Vec3d Axis;
    Vec3d Across;
    float HalfRadians = 0.0f;
    float Length = 0.0f;

    OpenedFan(const AngleFan& fan, const PixelProjection& view)
        : Apex(fan.Apex)
        , Axis(fan.Axis)
        , Across(fan.Across.value_or(AcrossTheView(fan.Axis, view)))
        , HalfRadians(ToRadians(fan.Measure == FanMeasure::EdgeToEdge ? fan.Value * 0.5f : fan.Value))
        , Length(fan.EdgeLength > 0.0f ? fan.EdgeLength : MetresOf(kAngleEdgeDp, fan.Apex, view))
    {
    }

    [[nodiscard]] Vec3d Rim(float side) const
    {
        const float radians = HalfRadians * side;
        return Apex + (Axis * std::cos(radians) + Across * std::sin(radians)) * Length;
    }
};

// Where the ray meets the sphere the edges' tips move on: the front or the back
// of it, whichever the knob is on, or its outline when the ray misses.
Vec3d OnRimSphere(const Ray3d& ray, const Vec3d& centre, float radius, const Vec3d& knob)
{
    const Vec3d closest = ray.Origin + ray.Direction * (centre - ray.Origin).Dot(ray.Direction);
    const Vec3d out = closest - centre;
    const float depthSquared = radius * radius - out.SqrMagnitude();
    if (depthSquared <= 0.0f)
        return centre + out.Normalized() * radius;
    const Vec3d depth = ray.Direction * std::sqrt(depthSquared);
    // Rounding would pick a side for a knob on the outline, so that counts as the front.
    const bool behind = (knob - closest).Dot(ray.Direction) > radius * kOutlineSlack;
    return behind ? closest + depth : closest - depth;
}

// Seen nearly edge-on, the fan's plane is too thin to point at, so the pointer
// moves the edge's tip about the apex instead.
std::optional<Vec3d> PointerOnFan(const OpenedFan& fan, const Vec3d& knob, const Ray3d& ray)
{
    const Vec3d normal = fan.Axis.Cross(fan.Across);
    if (std::abs(ray.Direction.Dot(normal)) < kLeastTilt)
        return OnRimSphere(ray, fan.Apex, fan.Length, knob);
    return GizmoMath::RayPlanePoint(ray, fan.Apex, normal);
}
} // namespace

std::optional<Vec3d> RadiusRing::Knob(const PixelProjection& view) const
{
    return Centre + view.Right() * Value;
}

void RadiusRing::AppendStrokes(const PixelProjection& view, const Vec4& colour,
                               std::vector<EditorLineSegment>& out) const
{
    AppendArc(out, { .Centre = Centre, .Zero = view.Right(), .Quarter = view.Up(), .Radius = Value }, 0.0f, kFullTurn,
              colour, kStrokePixels, kRingSegments);
}

std::optional<float> RadiusRing::ValueAt(const PixelProjection& view, Vec2d pointer) const
{
    const std::optional<ProjectedPoint> centre = view.WorldToPixel(Centre);
    if (!centre)
        return std::nullopt;
    return std::max(Smallest, (pointer - centre->Pixel).Magnitude() * view.WorldSizeForPixels(Centre, 1.0f));
}

std::optional<Vec3d> AxisRadius::Knob(const PixelProjection& view) const
{
    return Centre + AcrossTheView(Axis, view) * Value;
}

void AxisRadius::AppendStrokes(const PixelProjection& view, const Vec4& colour,
                               std::vector<EditorLineSegment>& out) const
{
    out.push_back({ Centre, Centre + AcrossTheView(Axis, view) * Value, colour, kStrokePixels });
}

std::optional<float> AxisRadius::ValueAt(const PixelProjection& view, Vec2d pointer) const
{
    if (SeenEndOn(Axis, view))
        return RadiusRing{ .Centre = Centre, .Value = Value, .Smallest = Smallest }.ValueAt(view, pointer);
    const std::optional<double> out =
        GizmoMath::ClosestAxisParam(Centre, AcrossTheView(Axis, view), view.RayThroughPixel(pointer));
    if (!out)
        return std::nullopt;
    return std::max(Smallest, std::abs(static_cast<float>(*out)));
}

std::optional<Vec3d> AngleFan::Knob(const PixelProjection& view) const
{
    return OpenedFan(*this, view).Rim(Side);
}

void AngleFan::AppendStrokes(const PixelProjection& view, const Vec4& colour,
                             std::vector<EditorLineSegment>& out) const
{
    const OpenedFan fan(*this, view);
    out.push_back({ fan.Apex, fan.Rim(1.0f), colour, kStrokePixels });
    out.push_back({ fan.Apex, fan.Rim(-1.0f), colour, kStrokePixels });
    AppendArc(out,
              { .Centre = fan.Apex, .Zero = fan.Axis, .Quarter = fan.Across, .Radius = fan.Length * kArcAlongEdge },
              -fan.HalfRadians, fan.HalfRadians, colour, kStrokePixels, kRingSegments);
}

std::optional<float> AngleFan::ValueAt(const PixelProjection& view, Vec2d pointer) const
{
    const OpenedFan fan(*this, view);
    const std::optional<Vec3d> at = PointerOnFan(fan, fan.Rim(Side), view.RayThroughPixel(pointer));
    if (!at)
        return std::nullopt;
    const Vec3d offset = *at - Apex;
    const float along = offset.Dot(Axis);
    const float across = Across ? std::abs(offset.Dot(*Across)) : (offset - Axis * along).Magnitude();
    const float degrees = ToDegrees(std::atan2(across, along));
    return std::clamp(Measure == FanMeasure::EdgeToEdge ? degrees * 2.0f : degrees, Smallest, Largest);
}

std::optional<Vec3d> TurnLimit::Knob(const PixelProjection& view) const
{
    return KnobOfTurn(*this, EdgeDp * (Side < 0.0f ? kLowerTurnReach : 1.0f), view);
}

void TurnLimit::AppendStrokes(const PixelProjection& view, const Vec4& colour,
                              std::vector<EditorLineSegment>& out) const
{
    out.push_back({ MiddleOfTurn(*this, view), *Knob(view), colour, kStrokePixels });
}

std::optional<float> TurnLimit::ValueAt(const PixelProjection& view, Vec2d pointer) const
{
    const std::optional<float> degrees = TurnUnder(*this, view, pointer);
    if (!degrees)
        return std::nullopt;
    const float outward = Side * *degrees;
    // The angle wraps to negative past half a turn: there the limit stays at its furthest.
    return Side * (outward < -90.0f ? 180.0f : std::max(0.0f, outward));
}

std::optional<Vec3d> AxisTurn::Knob(const PixelProjection& view) const
{
    return KnobOfTurn(*this, EdgeDp, view);
}

void AxisTurn::AppendStrokes(const PixelProjection& view, const Vec4& colour, std::vector<EditorLineSegment>& out) const
{
    out.push_back({ MiddleOfTurn(*this, view), *Knob(view), colour, kStrokePixels });
}

std::optional<float> AxisTurn::ValueAt(const PixelProjection& view, Vec2d pointer) const
{
    return TurnUnder(*this, view, pointer);
}

std::optional<Vec3d> AxisDistance::Knob(const PixelProjection& view) const
{
    if (SeenEndOn(Axis, view))
        return std::nullopt;
    return SlideOrigin(*this, view) + Axis * Value;
}

void AxisDistance::AppendStrokes(const PixelProjection& view, const Vec4& colour,
                                 std::vector<EditorLineSegment>& out) const
{
    if (const std::optional<Vec3d> knob = Knob(view))
        out.push_back({ Origin + Axis * Value, *knob, colour, kStrokePixels });
}

std::optional<float> AxisDistance::ValueAt(const PixelProjection& view, Vec2d pointer) const
{
    const std::optional<double> along =
        GizmoMath::ClosestAxisParam(SlideOrigin(*this, view), Axis, view.RayThroughPixel(pointer));
    if (!along)
        return std::nullopt;
    return std::clamp(static_cast<float>(*along), Smallest, Largest);
}

std::optional<Vec3d> HandleKnobPoint(const HandleShape& shape, const PixelProjection& view)
{
    return std::visit(
        [&]<typename Shape>(const Shape& kind) -> std::optional<Vec3d> {
            if constexpr (HasKnob<Shape>)
                return kind.Knob(view);
            else
                return std::nullopt;
        },
        shape);
}

void AppendHandleStrokes(const HandleShape& shape, const PixelProjection& view, const Vec4& colour,
                         std::vector<EditorLineSegment>& out)
{
    std::visit(
        [&]<typename Shape>(const Shape& kind) {
            if constexpr (HasKnob<Shape>)
                kind.AppendStrokes(view, colour, out);
        },
        shape);
}

std::optional<float> HandleValueAt(const HandleShape& shape, const PixelProjection& view, Vec2d pointer)
{
    return std::visit(
        [&]<typename Shape>(const Shape& kind) -> std::optional<float> {
            if constexpr (HasKnob<Shape>)
                return kind.ValueAt(view, pointer);
            else
                return std::nullopt;
        },
        shape);
}

bool MeasuresAngle(const HandleShape& shape)
{
    return std::visit([]<typename Shape>(const Shape&) { return MeasuresAnAngle<Shape>; }, shape);
}

std::string HandleReadoutText(std::string_view label, const HandleShape& shape)
{
    return std::visit(
        [&]<typename Shape>(const Shape& kind) {
            return MeasuresAnAngle<Shape> ? std::format("{}  {:.1f}\xC2\xB0", label, kind.Value)
                                          : std::format("{}  {:.2f}", label, kind.Value);
        },
        shape);
}
