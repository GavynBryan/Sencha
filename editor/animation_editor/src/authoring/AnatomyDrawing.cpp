#include "authoring/AnatomyDrawing.h"

#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyReading.h"
#include "authoring/AnimationStageMarks.h"

#include "EditorTheme.h"
#include "handles/CollisionShapeHandles.h"
#include "viewport/PixelProjection.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>

namespace
{
constexpr float kEdgeWidth = 1.5f;
constexpr float kPickedEdgeWidth = 2.5f;
constexpr float kGhostEdgeWidth = 1.0f;
constexpr float kHangWidth = 1.5f;
constexpr float kPickedHangWidth = 2.5f;
constexpr float kDash = 0.02f; // metres
constexpr const char* kProblemMark = "!";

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

// What is left of a part that has nothing to do with the picked one.
PartLook SteppedBack(PartLook look)
{
    look.Fill.W = 0.0f;
    look.Edge.W *= 0.35f;
    return look;
}

// With a part picked, all but it, what it hangs from and the one that changes with it.
bool StandsBack(const DrawnBody& body, std::size_t part)
{
    return body.Picked && part != *body.Picked && part != body.Across
        && body.Reading.Body.Parts[*body.Picked].HangsFrom != static_cast<std::int16_t>(part);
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
    const PartLook plain{ EditorTheme::AnatomyGhost, EditorTheme::AnatomyGhostEdge };
    const PartLook ghost = body.Picked ? SteppedBack(plain) : plain;
    for (const std::size_t index : body.Reading.Ghosts)
    {
        const AnatomyGuess& guess = body.Reading.Guess.Parts[index];
        const bool offered = std::ranges::find(body.Offered, index) != body.Offered.end();
        DrawShape(guess.Shape, body.Posed.BoneFrame(guess.Bone), offered ? Brighter(plain) : ghost, kGhostEdgeWidth,
                  view, marks);
        if (!guess.AgainstSkeleton)
            continue;
        const AnatomyGuess& held = body.Reading.Guess.Parts[static_cast<std::size_t>(guess.HangsFrom)];
        const Vec3d middle = MiddleOfGuess(body.Posed, guess);
        const Vec3d end = MiddleOfGuess(body.Posed, held);
        AppendDashes(marks.Strokes, middle, end, EditorTheme::AnatomyGhostEdge, kHangWidth);
        if (body.Pointed == AnatomyHit{ .What = AnatomyHit::Kind::Guess, .Index = index })
            AppendLabel(marks, view, (middle + end) * 0.5f,
                        std::format("The {} goes on the {}, which it touches: nothing to do",
                                    SpokenPartName(guess.Name), SpokenPartName(held.Name)), false);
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
    const PartLook plain{ EditorTheme::AnatomyPart, EditorTheme::AnatomyPartEdge };
    const Vec4 colour = picked                  ? EditorTheme::AnatomyPickedEdge
                        : StandsBack(body, part) ? SteppedBack(plain).Edge
                                                 : plain.Edge;
    if (body.Reading.HangsAgainstSkeleton(body.Posed.Character, part))
        AppendDashes(marks.Strokes, *from, *to, colour, width);
    else
        marks.Strokes.push_back({ *from, *to, colour, width });
}

// The picked part is the one filled thing.
PartLook LookOf(const DrawnBody& body, std::size_t part, std::size_t shape)
{
    const PartLook picked{ EditorTheme::AnatomyPicked, EditorTheme::AnatomyPickedEdge };
    if (body.Picked == part)
        return body.PickedShape == shape ? picked : Fainter(picked);
    PartLook other{ EditorTheme::AnatomyPart, EditorTheme::AnatomyPartEdge };
    if (body.Picked)
        other.Fill.W = 0.0f;
    return other;
}

void DrawParts(const DrawnBody& body, const PixelProjection& view, AnimationStageMarks& marks)
{
    for (std::size_t part = 0; part < body.Reading.Body.Parts.size(); ++part)
    {
        if (!body.Reading.Bones[part] || (body.Alone && body.Picked != part))
            continue;
        const bool picked = body.Picked == part;
        const bool pointed = !picked && body.Pointed == AnatomyHit{ .What = AnatomyHit::Kind::Part, .Index = part };
        const bool back = !pointed && StandsBack(body, part);
        const std::vector<AnatomyShape>& shapes = body.Reading.Body.Parts[part].Shapes;
        for (std::size_t shape = 0; shape < shapes.size(); ++shape)
        {
            const PartLook look = LookOf(body, part, shape);
            DrawShape(shapes[shape].Shape, body.Posed.BoneFrame(*body.Reading.Bones[part]),
                      pointed ? Brighter({ EditorTheme::AnatomyPart, look.Edge }) : back ? SteppedBack(look) : look,
                      picked ? kPickedEdgeWidth : kEdgeWidth, view, marks);
        }
        if (!body.Alone)
            DrawHang(body, part, marks);
    }
}

void LabelPart(const DrawnBody& body, std::size_t part, std::string text, bool warns, const PixelProjection& view,
               AnimationStageMarks& marks)
{
    if (const std::optional<Vec3d> middle = MiddleOfPart(body.Posed, body.Reading, part))
        AppendLabel(marks, view, *middle, std::move(text), warns);
}

// A mark on every part with a problem, and over those the words of the picked part and of the one pointed at.
void LabelParts(const DrawnBody& body, const PixelProjection& view, AnimationStageMarks& marks)
{
    const std::optional<std::size_t> pointed = body.Pointed && body.Pointed->What == AnatomyHit::Kind::Part
                                                 ? std::optional(body.Pointed->Index)
                                                 : std::nullopt;
    for (const AnatomyProblem& problem : body.Reading.Problems)
        if (problem.Part != body.Picked && problem.Part != pointed)
            LabelPart(body, problem.Part, kProblemMark, true, view, marks);
    if (body.Picked)
        if (const AnatomyProblem* problem = body.Reading.ProblemOf(*body.Picked))
            LabelPart(body, *body.Picked, problem->OnPart, true, view, marks);
    if (!pointed || pointed == body.Picked)
        return;
    const AnatomyProblem* problem = body.Reading.ProblemOf(*pointed);
    LabelPart(body, *pointed, problem != nullptr ? problem->Text : SpokenPartName(body.Reading.Body.Parts[*pointed].Name),
              problem != nullptr, view, marks);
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

Vec3d EyeOf(const PixelProjection& view)
{
    return view.RayThroughPixel(view.Region().Position + view.Region().Size * 0.5f).Origin;
}

void DrawnBody::Draw(const PixelProjection& view, AnimationStageMarks& marks) const
{
    if (!Alone)
        DrawGhosts(*this, view, marks);
    DrawParts(*this, view, marks);
    if (!Alone)
        LabelParts(*this, view, marks);
}
