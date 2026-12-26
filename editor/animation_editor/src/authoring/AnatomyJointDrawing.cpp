#include "authoring/AnatomyJointDrawing.h"

#include "authoring/AnatomyPlacement.h"
#include "authoring/AnatomyProblems.h"
#include "authoring/AnimationStageMarks.h"

#include "EditorTheme.h"
#include "handles/HandleShapes.h"
#include "render/LineShapes.h"
#include "render/ShapeFills.h"
#include "ui/EditorUiStyle.h"
#include "viewport/PixelProjection.h"

#include <math/Angle.h>
#include <math/geometry/Segment.h>

#include <algorithm>
#include <format>
#include <string_view>

namespace
{
constexpr float kLineWidth = 1.5f;
constexpr float kBandWidth = 4.0f;
constexpr float kReachDp = 6.0f;
// A joint's marks are a fixed size on screen, in design pixels: what it allows, then the band the clips use.
constexpr float kAllowedDp = 70.0f;
constexpr float kUsedDp = 80.0f;
constexpr float kTwistBandDp = kTwistDialDp + 6.0f;
// Pieces of each side of the outline round the clips' leans.
constexpr int kPiecesOfSide = 8;

std::string Degrees(float turn)
{
    return std::format("{:.0f}\xC2\xB0", ToDegrees(turn));
}

class JointDrawing
{
public:
    JointDrawing(const PlacedJoint& joint, const AnatomyJoint& allowed, const UsedBend& used,
                 const PosedMoments& moments, const PixelProjection& view, AnimationStageMarks& marks)
        : Joint(joint)
        , Allowed(allowed)
        , Used(used)
        , Past(PastLimitsOf(allowed, used))
        , Moments(moments)
        , View(view)
        , Marks(marks)
    {
    }

    std::vector<NamedStrokes> Take() &&
    {
        const bool cone = Allowed.Kind == AnatomyJointKind::Cone;
        if (cone)
        {
            DrawLean();
            DrawTurns("twist", Joint.Centre + Joint.Axis * Length(kTwistDialAlongDp), Length(kTwistDialDp),
                      Length(kTwistBandDp));
        }
        else
            DrawTurns("bend", Joint.Centre, Length(kAllowedDp), Length(kUsedDp));
        const std::size_t first = Marks.Strokes.size();
        Marks.Strokes.push_back({ Joint.Centre, Joint.Centre + Joint.Lies * Length(cone ? kAngleEdgeDp : kUsedDp),
                                  EditorTheme::AnatomyNow, kLineWidth });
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

    void NamePastLimit(std::size_t first, const PastLimit& past)
    {
        if (past)
            Name(first, PastLimitText(past, Moments), true);
    }

    void DrawLean()
    {
        const WireCone cone{ .Apex = Joint.Centre, .Axis = Joint.Axis, .Toward = Joint.Zero,
                             .Limit = SwingLimitOf(Allowed), .Length = Length(kAngleEdgeDp) };
        AppendConeMouthFill(Marks.Fills, cone, EditorTheme::AnatomyAllowed);
        std::size_t first = Marks.Strokes.size();
        AppendConeEdges(Marks.Strokes, cone, EditorTheme::Readout, kLineWidth);
        Name(first, IsRound(Allowed) ? std::format("It may lean {}", Degrees(Allowed.Swing))
                                     : std::format("It may lean {}, and {} crosswise", Degrees(Allowed.Swing),
                                                   Degrees(Allowed.SwingAcross)), false);
        first = Marks.Strokes.size();
        DrawUsedLeans(cone);
        if (Past.Lean)
            NamePastLimit(first, Past.Lean);
        else
            Name(first, std::format("Its clips lean it {}", Degrees(FurthestLeanOf(Used.Leans))), false);
    }

    // On the dome the cone's rim is the edge of, so it is inside the rim exactly where the cone allows it.
    void DrawUsedLeans(const WireCone& cone)
    {
        const std::size_t corners = Used.Leans.size();
        for (std::size_t corner = 0; corner < corners; ++corner)
        {
            const Vec2d from = HalfSinesOf(Used.Leans[corner].Lean);
            const Vec2d along = HalfSinesOf(Used.Leans[(corner + 1) % corners].Lean) - from;
            const auto lean = [&](float piece) {
                return LeanAtHalfSines(from + along * (piece / static_cast<float>(kPiecesOfSide)));
            };
            for (int piece = 0; piece < kPiecesOfSide; ++piece)
            {
                const auto at = static_cast<float>(piece);
                const bool past = Past.Lean && PastSwing(cone.Limit, lean(at + 0.5f)) > 0.0f;
                Marks.Strokes.push_back({ cone.At(lean(at)), cone.At(lean(at + 1.0f)),
                                          past ? EditorTheme::AnatomyPastLimit : EditorTheme::AnatomyUsed, kBandWidth });
            }
        }
    }

    void DrawTurns(std::string_view does, const Vec3d& centre, float inside, float outside)
    {
        const WireCircle circle{ .Centre = centre, .Zero = Joint.Zero,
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
        const float least = Used.Least;
        const float most = Used.Most;
        const float within = Past.Back ? Allowed.MinTurn : least;
        const float until = Past.On ? Allowed.MaxTurn : most;
        NamePastLimit(stroke(least, within, EditorTheme::AnatomyPastLimit), Past.Back);
        Name(stroke(within, until, EditorTheme::AnatomyUsed),
             std::format("Its clips {} it from {} to {}", does, Degrees(least), Degrees(most)), false);
        NamePastLimit(stroke(until, most, EditorTheme::AnatomyPastLimit), Past.On);
    }

    const PlacedJoint& Joint;
    const AnatomyJoint& Allowed;
    const UsedBend& Used;
    PastLimits Past;
    const PosedMoments& Moments;
    const PixelProjection& View;
    AnimationStageMarks& Marks;
    std::vector<NamedStrokes> Named;
};
} // namespace

std::vector<NamedStrokes> DrawJoint(const PlacedJoint& joint, const AnatomyJoint& allowed, const UsedBend& used,
                                    const PosedMoments& moments, const PixelProjection& view, AnimationStageMarks& marks)
{
    if (allowed.Kind == AnatomyJointKind::Stiff)
        return {};
    return JointDrawing(joint, allowed, used, moments, view, marks).Take();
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
