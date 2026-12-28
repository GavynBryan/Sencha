#include "authoring/AnatomyActs.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyReading.h"
#include "authoring/AnatomyRoom.h"

#include <math/Angle.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/SwingTwist.h>

#include <algorithm>
#include <array>
#include <numbers>
#include <utility>
#include <vector>

namespace
{
constexpr float kNewSwing = ToRadians(30.0f);
constexpr float kNewTurn = ToRadians(35.0f);
constexpr float kNewTwist = ToRadians(20.0f);

// The same bones, and those across the middle from them; for one the guess has a part on, only where it has one there.
std::vector<std::uint16_t> OnBothSides(const AnatomyCharacter& character, const AnatomyFit& guess,
                                       std::span<const std::uint16_t> bones)
{
    std::vector<std::uint16_t> both(bones.begin(), bones.end());
    for (const std::uint16_t bone : bones)
        if (const std::optional<std::uint16_t> across = OppositeJoint(character.Skeleton, character.Bound, bone);
            across && std::ranges::find(both, *across) == both.end()
            && (guess.PartOn(*across) || !guess.PartOn(bone)))
            both.push_back(*across);
    return both;
}

// Of the bones to keep parts on and those of loose parts, the ones the guess would have to set apart.
std::vector<std::uint16_t> BonesToSetApart(const AnatomyReading& reading, std::span<const std::uint16_t> asked)
{
    std::vector<std::uint16_t> bones(asked.begin(), asked.end());
    for (const std::size_t part : LooseParts(reading.Body))
        if (reading.Bones[part])
            bones.push_back(*reading.Bones[part]);
    std::erase_if(bones, [&](std::uint16_t bone) { return reading.Guess.PartOn(bone).has_value(); });
    return bones;
}

AnatomyJoint JointAgainst(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                          std::size_t onto)
{
    std::vector<Quatf> turns;
    if (reading.Bones[part] && reading.Bones[onto])
        turns = TurnsAgainst(character.Moments, *reading.Bones[part], *reading.Bones[onto]);
    return GuessedJoint(LiesAlong(reading.Body.Parts[part]), turns);
}

// Of the flesh of the part's bone, what is nearer this shape than the part's others.
std::vector<std::uint32_t> FleshOfShape(const AnatomyCharacter& character, const AnatomyReading& reading,
                                        std::size_t part, std::size_t shape)
{
    const std::uint16_t bone = *reading.Bones[part];
    const std::optional<std::size_t> guess = reading.Guess.PartOn(bone);
    std::vector<std::uint32_t> flesh;
    if (!guess)
        return flesh;
    for (const std::uint32_t point : reading.Guess.Parts[*guess].Points)
    {
        const Vec3d inBone = character.Bound[bone].InverseTransformPoint(character.Flesh.Positions[point]);
        const auto nearest = std::ranges::min_element(reading.Body.Parts[part].Shapes, {}, [&](const AnatomyShape& one) {
            return CollisionShapeDistance(one.Shape, inBone);
        });
        if (nearest - reading.Body.Parts[part].Shapes.begin() == static_cast<std::ptrdiff_t>(shape))
            flesh.push_back(point);
    }
    return flesh;
}

// Where there is no flesh to fit, the shape and another a little further along.
std::array<CollisionShape, 2> TwoOf(const CollisionShape& shape)
{
    CollisionShape further = shape;
    further.Center += shape.Orientation.RotateVector(Vec3d::Up()) * (0.5f * CollisionShapeBoundingRadius(shape));
    return { shape, further };
}

// Whether somebody has given a part a name or said what a hit there counts as.
bool IsCalledSomething(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part)
{
    const AnatomyPart& at = reading.Body.Parts[part];
    return !at.Shapes.front().Region.empty() || std::ranges::none_of(character.Fits, [&](const AnatomyFit& fit) {
        const std::optional<std::size_t> guess = fit.PartOn(*reading.Bones[part]);
        return guess && fit.Parts[*guess].Name == at.Name;
    });
}

// A joint of the kind asked for where the clips suggest another.
AnatomyJoint PlainJoint(AnatomyJointKind kind, const Vec3d& along)
{
    if (kind == AnatomyJointKind::Hinge)
        return { .Kind = kind, .Axis = OrthonormalBasisOf(along).first, .MinTurn = -kNewTurn, .MaxTurn = kNewTurn };
    if (kind == AnatomyJointKind::Cone)
        return RoundCone(along, -kNewTwist, kNewTwist, kNewSwing);
    return {};
}

// Of the leans a cone allows, evenly round its rim; enough of them that a cone turned another way loses no room.
constexpr int kRimLeans = 64;

UsedBend AllowedBy(const AnatomyJoint& joint)
{
    UsedBend allowed{ .Least = joint.MinTurn, .Most = joint.MaxTurn, .Leans = {} };
    if (joint.Kind != AnatomyJointKind::Cone)
        return allowed;
    for (int lean = 0; lean < kRimLeans; ++lean)
    {
        const float round = 2.0f * std::numbers::pi_v<float> * static_cast<float>(lean) / static_cast<float>(kRimLeans);
        allowed.Leans.push_back({ .Lean = LeanOnRim(SwingLimitOf(joint), round) });
    }
    return allowed;
}

// What the joint across the middle uses, as a use of this one.
UsedBend SeenAcross(const UsedBend& used, const AnatomyJoint& other, const Transform3f& there, const AnatomyJoint& joint,
                    const Transform3f& here)
{
    const bool cone = joint.Kind == AnatomyJointKind::Cone;
    // A cone's twist goes the other way round in the mirror.
    UsedBend seen{ .Least = cone ? -used.Most : used.Least, .Most = cone ? -used.Least : used.Most, .Leans = {} };
    for (const UsedLean& leant : used.Leans)
    {
        const Vec3d pointing = MirroredDirection(Leant(other.Axis, other.Toward, leant.Lean), there, here);
        seen.Leans.push_back({ .Lean = LeanTo(pointing, joint.Axis, joint.Toward) });
    }
    return seen;
}

UsedBend Together(UsedBend used, const UsedBend& more)
{
    used.Least = std::min(used.Least, more.Least);
    used.Most = std::max(used.Most, more.Most);
    used.Leans.insert(used.Leans.end(), more.Leans.begin(), more.Leans.end());
    return used;
}
} // namespace

std::optional<std::size_t> PartDoneWith(const AnatomyCharacter& character, const AnatomyData& body, std::size_t part,
                                        AnatomySides sides)
{
    return sides == AnatomySides::Both ? OppositePart(body, character.Skeleton, character.Bound, part) : std::nullopt;
}

AnatomyKeeping KeepPartsOn(const AnatomyCharacter& character, const AnatomyReading& reading,
                           std::span<const std::uint16_t> bones, AnatomySides sides)
{
    const std::vector<std::uint16_t> asked = sides == AnatomySides::Both
                                               ? OnBothSides(character, reading.Guess, bones)
                                               : std::vector<std::uint16_t>(bones.begin(), bones.end());
    std::vector<std::uint16_t> apart = BonesToSetApart(reading, asked);
    std::optional<AnatomyFit> further;
    if (!apart.empty())
    {
        apart.insert(apart.end(), reading.Around.begin(), reading.Around.end());
        further = GuessWith(character, reading.Fineness, std::move(apart));
    }
    const AnatomyFit& guess = further ? *further : reading.Guess;
    std::vector<std::size_t> kept;
    for (const std::uint16_t bone : asked)
        if (const std::optional<std::size_t> part = guess.PartOn(bone))
            kept.push_back(*part);

    AnatomyKeeping keeping{ .Body = WithGuessesKept(reading.Body, guess, character.Skeleton, kept) };
    keeping.HasRoom = FitsInABody(keeping.Body);
    for (std::size_t part = reading.Body.Parts.size(); part < keeping.Body.Parts.size(); ++part)
    {
        const bool wanted = std::ranges::any_of(asked, [&](std::uint16_t bone) {
            return character.Skeleton.Joints[bone].Name == keeping.Body.Parts[part].Bone;
        });
        (wanted ? keeping.Asked : keeping.Joining).push_back(part);
    }
    return keeping;
}

AnatomyData RemovePart(const AnatomyCharacter& character, const AnatomyData& body, std::size_t part, AnatomySides sides)
{
    const std::optional<std::size_t> other = PartDoneWith(character, body, part, sides);
    AnatomyData without = WithoutPart(body, part);
    return other ? WithoutPart(std::move(without), *other > part ? *other - 1 : *other) : without;
}

AnatomyData ChangePart(const AnatomyCharacter& character, AnatomyData body, std::size_t part,
                       const AnatomyPartChange& change, AnatomySides sides)
{
    change(body.Parts[part]);
    return sides == AnatomySides::Both ? WithOppositeAlike(std::move(body), character.Skeleton, character.Bound, part)
                                       : body;
}

std::size_t ShapesSplittingAdds(const AnatomyCharacter& character, const AnatomyData& body, std::size_t part,
                                AnatomySides sides)
{
    const std::optional<std::size_t> other = PartDoneWith(character, body, part, sides);
    if (!other)
        return 1;
    const std::size_t before = body.Parts[part].Shapes.size() + body.Parts[*other].Shapes.size();
    return std::max(2 * (body.Parts[part].Shapes.size() + 1), before) - before;
}

AnatomyData SplitShape(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                       std::size_t shape, AnatomySides sides)
{
    if (!reading.Bones[part])
        return reading.Body;
    const std::array<CollisionShape, 2> halves =
        FitInTwo(character.Flesh, FleshOfShape(character, reading, part, shape), character.Bound[*reading.Bones[part]])
            .value_or(TwoOf(reading.Body.Parts[part].Shapes[shape].Shape));
    return ChangePart(character, reading.Body, part, [&](AnatomyPart& changed) {
        changed.Shapes[shape].Shape = halves[0];
        changed.Shapes.insert(changed.Shapes.begin() + static_cast<std::ptrdiff_t>(shape) + 1,
                              { .Shape = halves[1], .Region = std::string(changed.Shapes[shape].Region) });
    }, sides);
}

AnatomyData CountHitsAs(const AnatomyCharacter& character, AnatomyData body, std::size_t part, std::size_t shape,
                        const std::string& region, AnatomySides sides)
{
    const std::optional<std::size_t> other = PartDoneWith(character, body, part, sides);
    body.Parts[part].Shapes[shape].Region = region;
    if (other && shape < body.Parts[*other].Shapes.size())
        body.Parts[*other].Shapes[shape].Region = region;
    return body;
}

AnatomyData HangPart(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                     std::size_t onto, AnatomySides sides)
{
    const auto hung = [&](AnatomyData body, std::size_t one, std::size_t from) {
        const AnatomyPart& before = reading.Body.Parts[one];
        const AnatomyJoint joint =
            before.HangsFrom == kHangsFromNothing ? JointAgainst(character, reading, one, from) : before.Joint;
        return WithPartHung(std::move(body), one, from, joint);
    };
    AnatomyData body = hung(reading.Body, part, onto);
    if (const std::optional<std::size_t> other = PartDoneWith(character, body, part, sides); other && *other != onto)
        body = hung(std::move(body), *other, PartDoneWith(character, body, onto, sides).value_or(onto));
    return body;
}

AnatomyData BendPartAs(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                       AnatomyJointKind kind, AnatomySides sides)
{
    const AnatomyPart& before = reading.Body.Parts[part];
    if (before.HangsFrom == kHangsFromNothing)
        return reading.Body;
    AnatomyJoint joint = JointAgainst(character, reading, part, static_cast<std::size_t>(before.HangsFrom));
    if (joint.Kind != kind)
        joint = PlainJoint(kind, LiesAlong(before));
    return ChangePart(character, reading.Body, part, [&](AnatomyPart& changed) { changed.Joint = joint; }, sides);
}

AnatomyData DivideAs(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t fineness)
{
    const AnatomyFit guess = GuessWith(character, fineness, reading.Around);
    std::vector<bool> follows = reading.AsGuessed;
    for (std::size_t part = 0; part < follows.size(); ++part)
        if (follows[part] && !guess.PartOn(*reading.Bones[part]) && IsCalledSomething(character, reading, part))
            follows[part] = false;
    return Refitted(reading.Body, guess, character.Skeleton, follows);
}

AnatomyData UseGuessFor(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                        AnatomySides sides)
{
    std::vector<bool> follows(reading.Body.Parts.size(), false);
    follows[part] = true;
    if (const std::optional<std::size_t> other = PartDoneWith(character, reading.Body, part, sides))
        follows[*other] = true;
    return Refitted(reading.Body, reading.Guess, character.Skeleton, follows);
}

AnatomyData GuessJointAgain(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part)
{
    const std::int16_t held = reading.Body.Parts[part].HangsFrom;
    AnatomyData body = reading.Body;
    body.Parts[part].Joint = held == kHangsFromNothing
                               ? AnatomyJoint{}
                               : JointAgainst(character, reading, part, static_cast<std::size_t>(held));
    return body;
}

AnatomyData HangAsGuessed(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part)
{
    AnatomyData body = reading.Body;
    body.Parts[part].HangsFrom = kHangsFromNothing;
    body.Parts[part].Joint = {};
    return WithGuessesKept(std::move(body), reading.Guess, character.Skeleton, {});
}

AnatomyData AllowWhatClipsUse(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                              AnatomySides sides)
{
    AnatomyData body = reading.Body;
    AnatomyJoint& joint = body.Parts[part].Joint;
    const std::optional<std::size_t> other = PartDoneWith(character, body, part, sides);
    if (!other)
    {
        joint = WidenedTo(joint, reading.Used[part]);
        return body;
    }
    AnatomyJoint& across = body.Parts[*other].Joint;
    // Of a round cone and an oval the oval is widened, whichever side is picked, so that neither gains room nobody uses.
    if (IsRound(joint) && !IsRound(across))
        return AllowWhatClipsUse(character, reading, *other, sides);
    const Transform3f& here = character.Bound[*reading.Bones[part]];
    const Transform3f& there = character.Bound[*reading.Bones[*other]];
    // Two sides that bend about different axes have no limit in common to share.
    if (!TurnsAboutOneAxis(MirroredJoint(across, there, here), joint))
    {
        joint = WidenedTo(joint, reading.Used[part]);
        across = WidenedTo(across, reading.Used[*other]);
        return body;
    }
    const UsedBend theirs = Together(reading.Used[*other], AllowedBy(across));
    joint = WidenedTo(joint, Together(reading.Used[part], SeenAcross(theirs, across, there, joint, here)));
    across = MirroredJoint(joint, here, there);
    return body;
}
