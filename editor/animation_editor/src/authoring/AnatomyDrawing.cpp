#include "authoring/AnatomyDrawing.h"

#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyReading.h"
#include "authoring/AnimationStageMarks.h"

#include "EditorTheme.h"
#include "handles/CollisionShapeHandles.h"
#include "render/LineShapes.h"
#include "render/ShapeFills.h"
#include "ui/EditorUiStyle.h"
#include "viewport/PixelProjection.h"

#include <math/geometry/3d/OrthonormalBasis.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <string>

namespace
{
constexpr float kEdgeWidth = 1.5f;
constexpr float kGhostEdgeWidth = 1.0f;
constexpr float kHangWidth = 1.5f;
constexpr float kPickedHangWidth = 2.5f;
constexpr float kBandWidth = 4.0f;
constexpr float kDash = 0.02f; // metres
// A joint's marks are a fixed size on screen, in design pixels: what it allows, then the band the clips use.
constexpr float kAllowedDp = 70.0f;
constexpr float kUsedDp = 80.0f;
constexpr float kTwistDp = 40.0f;
constexpr float kFullTurn = 2.0f * std::numbers::pi_v<float>;

struct PartLook
{
    Vec4 Fill;
    Vec4 Edge;
};

PartLook Brighter(PartLook look)
{
    look.Fill.W = std::min(look.Fill.W * 1.6f, 1.0f);
    look.Edge = EditorTheme::Hover;
    return look;
}

PartLook Fainter(PartLook look)
{
    look.Fill.W *= 0.3f;
    look.Edge.W *= 0.3f;
    return look;
}

void AppendDashes(std::vector<EditorLineSegment>& out, const Vec3d& from, const Vec3d& to, const Vec4& colour,
                  float width)
{
    const float length = (to - from).Magnitude();
    const int dashes = std::max(1, static_cast<int>(length / (2.0f * kDash)));
    for (int dash = 0; dash < dashes; ++dash)
    {
        const float start = static_cast<float>(dash) / static_cast<float>(dashes);
        const float end = start + 0.5f / static_cast<float>(dashes);
        out.push_back({ from + (to - from) * start, from + (to - from) * end, colour, width });
    }
}

void AppendLabel(AnimationStageMarks& marks, const PixelProjection& view, const Vec3d& at, std::string text, bool warns)
{
    if (const std::optional<ProjectedPoint> pixel = view.WorldToPixel(at))
        marks.Labels.push_back({ .At = pixel->Pixel, .Text = std::move(text), .Warns = warns });
}

Vec3d EyeOf(const PixelProjection& view)
{
    return view.RayThroughPixel(view.Region().Position + view.Region().Size * 0.5f).Origin;
}

void DrawShape(const CollisionShape& shape, const Transform3f& frame, const PartLook& look, float edgeWidth,
               const PixelProjection& view, AnimationStageMarks& marks)
{
    const PlacedCollisionShape placed = PlaceCollisionShape(shape, frame);
    AppendCollisionShapeFill(marks.Fills, placed, EyeOf(view), look.Fill);
    AppendCollisionShapeEdges(marks.Strokes, placed, look.Edge, edgeWidth);
}

Vec3d MiddleOfGuess(const PosedCharacter& posed, const AnatomyGuess& guess)
{
    return posed.BoneFrame(guess.Bone).TransformPoint(guess.Shape.Center);
}

void DrawGhosts(const DrawnBody& body, const PixelProjection& view, AnimationStageMarks& marks)
{
    const PartLook ghost{ EditorTheme::AnatomyGhost, EditorTheme::AnatomyGhostEdge };
    for (const std::size_t index : body.Reading.Ghosts)
    {
        const AnatomyGuess& guess = body.Reading.Guess.Parts[index];
        const bool pointed = body.Pointed == AnatomyHit{ .What = AnatomyHit::Kind::Guess, .Index = index };
        DrawShape(guess.Shape, body.Posed.BoneFrame(guess.Bone), pointed ? Brighter(ghost) : ghost, kGhostEdgeWidth,
                  view, marks);
        const Vec3d middle = MiddleOfGuess(body.Posed, guess);
        if (guess.AgainstSkeleton)
        {
            const AnatomyGuess& held = body.Reading.Guess.Parts[static_cast<std::size_t>(guess.HangsFrom)];
            const Vec3d end = MiddleOfGuess(body.Posed, held);
            AppendDashes(marks.Strokes, middle, end, EditorTheme::ProblemWarning, kHangWidth);
            AppendLabel(marks, view, (middle + end) * 0.5f, std::format("hangs from the {}?", SpokenPartName(held.Name)),
                        true);
        }
    }
}

void DrawHang(const DrawnBody& body, std::size_t part, AnimationStageMarks& marks)
{
    const std::int16_t held = body.Reading.Body.Parts[part].HangsFrom;
    if (held == kHangsFromNothing)
        return;
    const std::optional<Vec3d> from = MiddleOfPart(body.Posed, body.Reading, part);
    const std::optional<Vec3d> to = MiddleOfPart(body.Posed, body.Reading, static_cast<std::size_t>(held));
    if (!from || !to)
        return;
    const bool picked = body.Picked == part;
    const float width = picked ? kPickedHangWidth : kHangWidth;
    const Vec4 colour = picked ? EditorTheme::AnatomyPickedEdge : EditorTheme::AnatomyPartEdge;
    if (body.Reading.HangsAgainstSkeleton(body.Posed.Character, part))
        AppendDashes(marks.Strokes, *from, *to, colour, width);
    else
        marks.Strokes.push_back({ *from, *to, colour, width });
}

PartLook LookOf(const DrawnBody& body, std::size_t part, std::size_t shape)
{
    const PartLook picked{ EditorTheme::AnatomyPicked, EditorTheme::AnatomyPickedEdge };
    if (body.Picked == part)
        return body.PickedShape == shape ? picked : Fainter(picked);
    if (body.Reading.ProblemOf(part) != nullptr)
        return { EditorTheme::AnatomyWrong, EditorTheme::AnatomyWrongEdge };
    if (!body.Reading.AsGuessed[part])
        return { EditorTheme::AnatomyShaped, EditorTheme::AnatomyShapedEdge };
    return { EditorTheme::AnatomyPart, EditorTheme::AnatomyPartEdge };
}

void DrawParts(const DrawnBody& body, const PixelProjection& view, AnimationStageMarks& marks)
{
    for (std::size_t part = 0; part < body.Reading.Body.Parts.size(); ++part)
    {
        if (!body.Reading.Bones[part])
            continue;
        const bool pointed = body.Pointed == AnatomyHit{ .What = AnatomyHit::Kind::Part, .Index = part };
        const std::vector<AnatomyShape>& shapes = body.Reading.Body.Parts[part].Shapes;
        for (std::size_t shape = 0; shape < shapes.size(); ++shape)
        {
            const PartLook look = LookOf(body, part, shape);
            DrawShape(shapes[shape].Shape, body.Posed.BoneFrame(*body.Reading.Bones[part]),
                      pointed && body.Picked != part ? Brighter(look) : look, kEdgeWidth, view, marks);
        }
        DrawHang(body, part, marks);
    }
}

void LabelPart(const DrawnBody& body, std::size_t part, bool named, const PixelProjection& view,
               AnimationStageMarks& marks)
{
    const std::optional<Vec3d> middle = MiddleOfPart(body.Posed, body.Reading, part);
    if (!middle)
        return;
    if (const AnatomyProblem* problem = body.Reading.ProblemOf(part))
        AppendLabel(marks, view, *middle, named ? problem->Text : problem->OnPart, true);
    else if (named)
        AppendLabel(marks, view, *middle, SpokenPartName(body.Reading.Body.Parts[part].Name), false);
}

// What is wrong with any part, and over those what the pointer and the pick are on.
void LabelParts(const DrawnBody& body, const PixelProjection& view, AnimationStageMarks& marks)
{
    for (const AnatomyProblem& problem : body.Reading.Problems)
        LabelPart(body, problem.Part, false, view, marks);
    if (body.Picked)
        LabelPart(body, *body.Picked, false, view, marks);
    if (!body.Pointed)
        return;
    if (body.Pointed->What == AnatomyHit::Kind::Part && body.Pointed->Index != body.Picked)
        LabelPart(body, body.Pointed->Index, true, view, marks);
    if (body.Pointed->What == AnatomyHit::Kind::Guess)
    {
        const AnatomyGuess& guess = body.Reading.Guess.Parts[body.Pointed->Index];
        AppendLabel(marks, view, MiddleOfGuess(body.Posed, guess), std::format("Keep the {}", SpokenPartName(guess.Name)),
                    false);
    }
}

void DrawTurns(const PlacedJoint& joint, const AnatomyJoint& allowed, float inside, float outside,
               AnimationStageMarks& marks)
{
    const WireCircle circle{ .Centre = joint.Centre, .Zero = joint.Zero, .Quarter = joint.Axis.Cross(joint.Zero),
                             .Radius = inside };
    AppendSectorFill(marks.Fills, circle, allowed.MinTurn, allowed.MaxTurn, EditorTheme::AnatomyAllowed);
    WireCircle band = circle;
    band.Radius = outside;
    const auto used = [&](float from, float to, const Vec4& colour) {
        if (to > from)
            AppendArc(marks.Strokes, band, from, to, colour, kBandWidth);
    };
    const float least = joint.Used.Least;
    const float most = joint.Used.Most;
    used(least, std::min(most, allowed.MinTurn), EditorTheme::AnatomyPastLimit);
    used(std::max(least, allowed.MinTurn), std::min(most, allowed.MaxTurn), EditorTheme::AnatomyUsed);
    used(std::max(least, allowed.MaxTurn), most, EditorTheme::AnatomyPastLimit);
}

WireCircle RimAt(const PlacedJoint& joint, float lean, float length)
{
    return { .Centre = joint.Centre + joint.Axis * (length * std::cos(lean)), .Zero = joint.Zero,
             .Quarter = joint.Axis.Cross(joint.Zero), .Radius = length * std::sin(lean) };
}
} // namespace

std::optional<Vec3d> MiddleOfPart(const PosedCharacter& posed, const AnatomyReading& reading, std::size_t part)
{
    const AnatomyPart& at = reading.Body.Parts[part];
    if (!reading.Bones[part])
        return std::nullopt;
    const Transform3f frame = posed.BoneFrame(*reading.Bones[part]);
    return at.Shapes.empty() ? frame.Position : frame.TransformPoint(at.Shapes.front().Shape.Center);
}

void DrawnBody::Draw(const PixelProjection& view, AnimationStageMarks& marks) const
{
    DrawGhosts(*this, view, marks);
    DrawParts(*this, view, marks);
    LabelParts(*this, view, marks);
}

void DrawJoint(const PlacedJoint& joint, const AnatomyJoint& allowed, const PixelProjection& view,
               AnimationStageMarks& marks)
{
    if (allowed.Kind == AnatomyJointKind::Stiff)
        return;
    const auto length = [&](float dp) { return view.WorldSizeForPixels(joint.Centre, EditorUi::Px(dp)); };
    if (allowed.Kind == AnatomyJointKind::Hinge)
        DrawTurns(joint, allowed, length(kAllowedDp), length(kUsedDp), marks);
    else
    {
        const WireCircle rim = RimAt(joint, allowed.Swing, length(kAllowedDp));
        AppendConeFill(marks.Fills, joint.Centre, rim, EditorTheme::AnatomyAllowed);
        AppendArc(marks.Strokes, rim, 0.0f, kFullTurn, EditorTheme::Readout, kEdgeWidth);
        if (joint.Used.Lean > 0.0f)
            AppendArc(marks.Strokes, RimAt(joint, joint.Used.Lean, length(kUsedDp)), 0.0f, kFullTurn,
                      joint.Used.Lean > allowed.Swing ? EditorTheme::AnatomyPastLimit : EditorTheme::AnatomyUsed,
                      kBandWidth);
        DrawTurns(joint, allowed, length(kTwistDp), length(kTwistDp + kBandWidth), marks);
    }
    marks.Strokes.push_back({ joint.Centre, joint.Centre + joint.Lies * length(kUsedDp), EditorTheme::AnatomyNow,
                              kEdgeWidth });
}
