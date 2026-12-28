#include "authoring/AnatomyJointDrawing.h"

#include "authoring/AnatomyDrawing.h"
#include "authoring/AnatomyPlacement.h"
#include "authoring/AnatomyProblems.h"
#include "authoring/AnimationStageMarks.h"

#include "EditorTheme.h"
#include "handles/CollisionShapeHandles.h"
#include "render/ConeFans.h"
#include "render/LineShapes.h"
#include "render/ShapeFills.h"
#include "ui/EditorUiStyle.h"
#include "viewport/PixelProjection.h"

#include <math/Angle.h>
#include <math/geometry/Segment.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string_view>

namespace
{
constexpr float kLineWidth = 1.5f;
constexpr float kEdgeWidth = 2.0f;
constexpr float kBandWidth = 2.5f;
constexpr float kWorstWidth = 3.0f;
constexpr float kReachDp = 6.0f;
constexpr float kLeastLimbDp = 40.0f;
constexpr float kMostLimbDp = 96.0f;
constexpr float kLeastTwistDp = 16.0f;
constexpr float kOutsideTheShape = 1.25f;

std::string Degrees(float turn)
{
    return std::format("{:.0f}\xC2\xB0", ToDegrees(turn));
}

class JointDrawing
{
public:
    JointDrawing(const JointShown& shown, const PixelProjection& view, AnimationStageMarks& marks)
        : Shown(shown)
        , Joint(shown.Joint)
        , Allowed(shown.Part.Joint)
        , Past(PastLimitsOf(shown.Part.Joint, shown.Used))
        , Length(ShownLimbLength(shown.Joint, view))
        , View(view)
        , Marks(marks)
    {
    }

    std::vector<NamedStrokes> Take() &&
    {
        if (Allowed.Kind == AnatomyJointKind::Cone)
            DrawCone();
        else
            DrawBend();
        if (!Shown.Pointed)
            DrawNow();
        return std::move(Named);
    }

private:
    void DrawNow()
    {
        const std::size_t first = Marks.Strokes.size();
        Marks.Strokes.push_back({ Joint.Centre, Joint.Centre + Joint.Lies * Length, EditorTheme::AnatomyNow, kLineWidth });
        Name(first, "Where it is now", false);
    }

    // What the clips use of a turn, and how much of that is within the limits.
    struct Band
    {
        float Least = 0.0f;
        float Most = 0.0f;
        PastLimit Back;
        PastLimit On;
    };

    void Name(std::size_t first, std::string says, bool warns)
    {
        if (first < Marks.Strokes.size())
            Named.push_back({ .Says = std::move(says), .First = first, .End = Marks.Strokes.size(), .Warns = warns });
    }

    void NamePastLimit(std::size_t first, const PastLimit& past)
    {
        if (past)
            Name(first, PastLimitText(past, Shown.Moments), true);
    }

    void DrawBand(const WireCircle& circle, const Band& band, float leastAllowed, float mostAllowed, std::string says)
    {
        const auto stroke = [&](float from, float to, const Vec4& colour) {
            const std::size_t first = Marks.Strokes.size();
            if (to > from)
                AppendArc(Marks.Strokes, circle, from, to, colour, kBandWidth);
            return first;
        };
        const float within = band.Back ? std::max(band.Least, leastAllowed) : band.Least;
        const float until = band.On ? std::min(band.Most, mostAllowed) : band.Most;
        NamePastLimit(stroke(band.Least, within, EditorTheme::AnatomyPastLimit), band.Back);
        Name(stroke(within, until, EditorTheme::AnatomyUsed), std::move(says), false);
        NamePastLimit(stroke(until, band.Most, EditorTheme::AnatomyPastLimit), band.On);
    }

    void DrawCone()
    {
        const WireCone cone{ .Apex = Joint.Centre, .Axis = Joint.Axis, .Toward = Joint.Zero,
                             .Limit = SwingLimitOf(Allowed), .Length = Length };
        if (Shown.Pointed == JointKnob::Turn)
            DrawTwist();
        else if (Shown.Pointed)
        {
            const ConeWidth width = Shown.Pointed == JointKnob::Lean ? ConeWidth::Toward : ConeWidth::Across;
            const float limit = WidthOf(cone.Limit, width);
            DrawStopped(cone.Axis.Cross(LeanWayOf(cone, width)), -limit, limit);
            AppendConeFan(Marks.Strokes, Marks.Fills, cone, width, true, EditorTheme::Readout, kEdgeWidth);
        }
        else
        {
            DrawFan(cone, ConeWidth::Toward, Shown.Leans.Toward);
            DrawFan(cone, ConeWidth::Across, Shown.Leans.Across);
            DrawWorstLean(cone);
            DrawTwist();
        }
    }

    // The part where it would stop, turned about the joint from rest to either limit.
    void DrawStopped(const Vec3d& about, float from, float to)
    {
        for (const float turn : { from, to })
        {
            const Transform3f stopped(Joint.Centre, Quatf::FromAxisAngle(about, turn) * Joint.Rest, Joint.Scale);
            for (const AnatomyShape& shape : Shown.Part.Shapes)
            {
                const PlacedCollisionShape placed = PlaceCollisionShape(shape.Shape, stopped);
                AppendCollisionShapeFill(Marks.Fills, placed, EyeOf(View), EditorTheme::AnatomyAtLimitFill);
                AppendCollisionShapeEdges(Marks.Strokes, placed, EditorTheme::AnatomyAtLimit, kLineWidth);
            }
        }
    }

    void DrawFan(const WireCone& cone, ConeWidth width, std::string_view leans)
    {
        const std::size_t first = Marks.Strokes.size();
        AppendConeFan(Marks.Strokes, Marks.Fills, cone, width, false, EditorTheme::Readout, kEdgeWidth);
        const float limit = WidthOf(cone.Limit, width);
        Name(first, std::format("It may lean {} {}", Degrees(limit), leans), false);

        Band used{ .Back = Past.Lean, .On = Past.Lean };
        for (const UsedLean& leant : Shown.Used.Leans)
        {
            const Vec2d halfSines = HalfSinesOf(leant.Lean);
            const float along = 2.0f * std::asin(width == ConeWidth::Toward ? halfSines.X : halfSines.Y);
            used.Least = std::min(used.Least, along);
            used.Most = std::max(used.Most, along);
        }
        DrawBand(FanOf(cone, width), used, -limit, limit,
                 std::format("Its clips lean it up to {} {}", Degrees(std::max(-used.Least, used.Most)), leans));
    }

    // Where the worst moment puts the limb, which may be between the two fans.
    void DrawWorstLean(const WireCone& cone)
    {
        const auto worst = std::ranges::find(Shown.Used.Leans, Past.Lean.At, &UsedLean::At);
        if (!Past.Lean || worst == Shown.Used.Leans.end())
            return;
        const std::size_t first = Marks.Strokes.size();
        const Vec3d end = cone.Apex + Leant(cone.Axis, cone.Toward, worst->Lean) * cone.Length;
        Marks.Strokes.push_back({ cone.Apex, end, EditorTheme::AnatomyPastLimit, kWorstWidth });
        NamePastLimit(first, Past.Lean);
    }

    void DrawTwist()
    {
        const WireCircle circle = TwistCircleOf(Joint, View);
        const std::size_t first = Marks.Strokes.size();
        if (Allowed.MaxTurn > Allowed.MinTurn)
            AppendArc(Marks.Strokes, circle, Allowed.MinTurn, Allowed.MaxTurn, EditorTheme::Readout, kEdgeWidth);
        Name(first, std::format("It may twist from {} to {}", Degrees(Allowed.MinTurn), Degrees(Allowed.MaxTurn)), false);
        if (!Shown.Pointed)
            DrawTurnBand(circle, "twist");
    }

    void DrawBend()
    {
        const WireCircle circle{ .Centre = Joint.Centre, .Zero = Joint.Zero, .Quarter = Joint.Axis.Cross(Joint.Zero),
                                 .Radius = Length };
        if (Shown.Pointed)
            DrawStopped(Joint.Axis, Allowed.MinTurn, Allowed.MaxTurn);
        const std::size_t first = Marks.Strokes.size();
        AppendFan(Marks.Strokes, Marks.Fills, circle, Allowed.MinTurn, Allowed.MaxTurn, Shown.Pointed.has_value(),
                  EditorTheme::Readout, kEdgeWidth);
        Name(first, std::format("It may bend from {} to {}", Degrees(Allowed.MinTurn), Degrees(Allowed.MaxTurn)), false);
        if (!Shown.Pointed)
            DrawTurnBand(circle, "bend");
    }

    void DrawTurnBand(const WireCircle& circle, std::string_view does)
    {
        const Band used{ .Least = Shown.Used.Least, .Most = Shown.Used.Most, .Back = Past.Back, .On = Past.On };
        DrawBand(circle, used, Allowed.MinTurn, Allowed.MaxTurn,
                 std::format("Its clips {} it from {} to {}", does, Degrees(used.Least), Degrees(used.Most)));
    }

    const JointShown& Shown;
    const PlacedJoint& Joint;
    const AnatomyJoint& Allowed;
    PastLimits Past;
    float Length;
    const PixelProjection& View;
    AnimationStageMarks& Marks;
    std::vector<NamedStrokes> Named;
};
} // namespace

float ShownLimbLength(const PlacedJoint& joint, const PixelProjection& view)
{
    return std::clamp(joint.Reach, view.WorldSizeForPixels(joint.Centre, EditorUi::Px(kLeastLimbDp)),
                      view.WorldSizeForPixels(joint.Centre, EditorUi::Px(kMostLimbDp)));
}

WireCircle TwistCircleOf(const PlacedJoint& joint, const PixelProjection& view)
{
    const Vec3d middle = joint.Centre + joint.Axis * (joint.Reach * 0.5f);
    return { .Centre = middle,
             .Zero = joint.Zero,
             .Quarter = joint.Axis.Cross(joint.Zero),
             .Radius = std::max(joint.Girth * kOutsideTheShape,
                                view.WorldSizeForPixels(middle, EditorUi::Px(kLeastTwistDp))) };
}

std::vector<NamedStrokes> DrawJoint(const JointShown& shown, const PixelProjection& view, AnimationStageMarks& marks)
{
    if (shown.Part.Joint.Kind == AnatomyJointKind::Stiff)
        return {};
    return JointDrawing(shown, view, marks).Take();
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
