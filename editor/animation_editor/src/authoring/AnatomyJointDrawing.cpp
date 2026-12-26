#include "authoring/AnatomyJointDrawing.h"

#include "authoring/AnatomyPlacement.h"
#include "authoring/AnimationStageMarks.h"

#include "EditorTheme.h"
#include "render/LineShapes.h"
#include "render/ShapeFills.h"
#include "ui/EditorUiStyle.h"
#include "viewport/PixelProjection.h"

#include <math/Angle.h>
#include <math/geometry/Segment.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>

namespace
{
constexpr float kLineWidth = 1.5f;
constexpr float kBandWidth = 4.0f;
constexpr float kReachDp = 6.0f;
// A joint's marks are a fixed size on screen, in design pixels: what it allows, then the band the clips use.
constexpr float kAllowedDp = 70.0f;
constexpr float kUsedDp = 80.0f;
constexpr float kTwistDp = 40.0f;
constexpr float kFullTurn = 2.0f * std::numbers::pi_v<float>;

std::string Degrees(float turn)
{
    return std::format("{:.0f}\xC2\xB0", ToDegrees(turn));
}

class JointDrawing
{
public:
    JointDrawing(const PlacedJoint& joint, const AnatomyJoint& allowed, const PosedMoments& moments,
                 const PixelProjection& view, AnimationStageMarks& marks)
        : Joint(joint)
        , Allowed(allowed)
        , Moments(moments)
        , View(view)
        , Marks(marks)
    {
    }

    std::vector<NamedStrokes> Take() &&
    {
        if (Allowed.Kind == AnatomyJointKind::Hinge)
            DrawTurns("bend", Length(kAllowedDp), Length(kUsedDp));
        else
        {
            DrawLean();
            DrawTurns("twist", Length(kTwistDp), Length(kTwistDp + kBandWidth));
        }
        const std::size_t first = Marks.Strokes.size();
        Marks.Strokes.push_back({ Joint.Centre, Joint.Centre + Joint.Lies * Length(kUsedDp), EditorTheme::AnatomyNow,
                                  kLineWidth });
        Name(first, "Where it is now", false);
        return std::move(Named);
    }

private:
    [[nodiscard]] float Length(float dp) const { return View.WorldSizeForPixels(Joint.Centre, EditorUi::Px(dp)); }

    void Name(std::size_t first, std::string says, bool warns)
    {
        if (first < Marks.Strokes.size())
            Named.push_back({ .Says = std::move(says), .First = first, .End = Marks.Strokes.size(), .Warns = warns });
    }

    void NamePastLimit(std::size_t first, float by, std::size_t moment)
    {
        if (by > 0.0f)
            Name(first, std::format("{} past its limit, furthest in {}", Degrees(by),
                                    Moments.Clips[Moments.ClipOf[moment]]), true);
    }

    [[nodiscard]] WireCircle RimAt(float lean, float length) const
    {
        return { .Centre = Joint.Centre + Joint.Axis * (length * std::cos(lean)), .Zero = Joint.Zero,
                 .Quarter = Joint.Axis.Cross(Joint.Zero), .Radius = length * std::sin(lean) };
    }

    void DrawLean()
    {
        const WireCircle rim = RimAt(Allowed.Swing, Length(kAllowedDp));
        AppendConeFill(Marks.Fills, Joint.Centre, rim, EditorTheme::AnatomyAllowed);
        std::size_t first = Marks.Strokes.size();
        AppendArc(Marks.Strokes, rim, 0.0f, kFullTurn, EditorTheme::Readout, kLineWidth);
        Name(first, std::format("It may lean {}", Degrees(Allowed.Swing)), false);
        if (Joint.Used.Lean <= 0.0f)
            return;
        const bool past = Joint.Used.Lean > Allowed.Swing;
        first = Marks.Strokes.size();
        AppendArc(Marks.Strokes, RimAt(Joint.Used.Lean, Length(kUsedDp)), 0.0f, kFullTurn,
                  past ? EditorTheme::AnatomyPastLimit : EditorTheme::AnatomyUsed, kBandWidth);
        if (past)
            NamePastLimit(first, Joint.Used.Lean - Allowed.Swing, Joint.Used.LeanAt);
        else
            Name(first, std::format("Its clips lean it {}", Degrees(Joint.Used.Lean)), false);
    }

    void DrawTurns(std::string_view does, float inside, float outside)
    {
        const WireCircle circle{ .Centre = Joint.Centre, .Zero = Joint.Zero,
                                 .Quarter = Joint.Axis.Cross(Joint.Zero), .Radius = inside };
        AppendSectorFill(Marks.Fills, circle, Allowed.MinTurn, Allowed.MaxTurn, EditorTheme::AnatomyAllowed);
        WireCircle band = circle;
        band.Radius = outside;
        const auto stroke = [&](float from, float to, const Vec4& colour) {
            const std::size_t first = Marks.Strokes.size();
            if (to > from)
                AppendArc(Marks.Strokes, band, from, to, colour, kBandWidth);
            return first;
        };
        const auto& [least, most, lean, leastAt, mostAt, leanAt] = Joint.Used;
        NamePastLimit(stroke(least, std::min(most, Allowed.MinTurn), EditorTheme::AnatomyPastLimit),
                      Allowed.MinTurn - least, leastAt);
        Name(stroke(std::max(least, Allowed.MinTurn), std::min(most, Allowed.MaxTurn), EditorTheme::AnatomyUsed),
             std::format("Its clips {} it from {} to {}", does, Degrees(least), Degrees(most)), false);
        NamePastLimit(stroke(std::max(least, Allowed.MaxTurn), most, EditorTheme::AnatomyPastLimit),
                      most - Allowed.MaxTurn, mostAt);
    }

    const PlacedJoint& Joint;
    const AnatomyJoint& Allowed;
    const PosedMoments& Moments;
    const PixelProjection& View;
    AnimationStageMarks& Marks;
    std::vector<NamedStrokes> Named;
};
} // namespace

std::vector<NamedStrokes> DrawJoint(const PlacedJoint& joint, const AnatomyJoint& allowed, const PosedMoments& moments,
                                    const PixelProjection& view, AnimationStageMarks& marks)
{
    if (allowed.Kind == AnatomyJointKind::Stiff)
        return {};
    return JointDrawing(joint, allowed, moments, view, marks).Take();
}

const NamedStrokes* StrokesUnder(const std::vector<NamedStrokes>& named, const PixelProjection& view,
                                 const AnimationStageMarks& marks, Vec2d pointer)
{
    const NamedStrokes* under = nullptr;
    float nearest = EditorUi::Px(kReachDp) * EditorUi::Px(kReachDp);
    for (const NamedStrokes& strokes : named)
        for (std::size_t stroke = strokes.First; stroke < strokes.End; ++stroke)
        {
            const std::optional<ProjectedPoint> from = view.WorldToPixel(marks.Strokes[stroke].A);
            const std::optional<ProjectedPoint> to = view.WorldToPixel(marks.Strokes[stroke].B);
            if (!from || !to)
                continue;
            if (const float away = SqrDistanceToSegment(pointer, from->Pixel, to->Pixel); away <= nearest)
            {
                nearest = away;
                under = &strokes;
            }
        }
    return under;
}
