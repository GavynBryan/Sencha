#include "authoring/AnatomyActs.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyMirror.h"
#include "authoring/AnatomyReading.h"

#include <math/Angle.h>
#include <math/geometry/3d/OrthonormalBasis.h>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace
{
constexpr float kNewSwing = ToRadians(30.0f);
constexpr float kNewTurn = ToRadians(35.0f);
constexpr float kNewTwist = ToRadians(20.0f);

std::optional<std::size_t> Across(const AnatomyCharacter& character, const AnatomyData& body, std::size_t part,
                                  AnatomySides sides)
{
    return sides == AnatomySides::Both ? OppositePart(body, character.Skeleton, character.Bound, part) : std::nullopt;
}

void AddOpposite(const AnatomyCharacter& character, std::uint16_t bone, std::vector<std::uint16_t>& bones)
{
    if (const std::optional<std::uint16_t> across = OppositeJoint(character.Skeleton, character.Bound, bone);
        across && std::ranges::find(bones, *across) == bones.end())
        bones.push_back(*across);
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
        return { .Kind = kind, .Axis = along, .MinTurn = -kNewTwist, .MaxTurn = kNewTwist, .Swing = kNewSwing };
    return {};
}
} // namespace

AnatomyData KeepGuesses(const AnatomyCharacter& character, const AnatomyReading& reading,
                        std::span<const std::size_t> guesses, AnatomySides sides)
{
    std::vector<std::size_t> kept(guesses.begin(), guesses.end());
    for (const std::size_t guess : guesses)
    {
        const std::optional<std::uint16_t> across =
            sides == AnatomySides::Both
                ? OppositeJoint(character.Skeleton, character.Bound, reading.Guess.Parts[guess].Bone)
                : std::nullopt;
        const std::optional<std::size_t> other = across ? reading.Guess.PartOn(*across) : std::nullopt;
        if (other && std::ranges::find(kept, *other) == kept.end())
            kept.push_back(*other);
    }
    return WithGuessesKept(reading.Body, reading.Guess, character.Skeleton, kept);
}

AnatomyData AddPartOn(const AnatomyCharacter& character, const AnatomyReading& reading, std::uint16_t bone,
                      AnatomySides sides)
{
    std::vector<std::uint16_t> added{ bone };
    if (sides == AnatomySides::Both)
        AddOpposite(character, bone, added);
    std::vector<std::uint16_t> apart = reading.Around;
    apart.insert(apart.end(), added.begin(), added.end());
    const AnatomyFit guess = GuessWith(character, reading.Fineness, std::move(apart));
    std::vector<std::size_t> kept;
    for (const std::uint16_t one : added)
        if (const std::optional<std::size_t> part = guess.PartOn(one))
            kept.push_back(*part);
    return WithGuessesKept(reading.Body, guess, character.Skeleton, kept);
}

AnatomyData RemovePart(const AnatomyCharacter& character, const AnatomyData& body, std::size_t part, AnatomySides sides)
{
    const std::optional<std::size_t> other = Across(character, body, part, sides);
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

AnatomyData SplitShape(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part,
                       std::size_t shape, AnatomySides sides)
{
    const std::size_t added = Across(character, reading.Body, part, sides) ? 2 : 1;
    if (!reading.Bones[part] || ShapeCount(reading.Body) + added > kMostBodyParts)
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
    const std::optional<std::size_t> other = Across(character, body, part, sides);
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
    if (const std::optional<std::size_t> other = Across(character, body, part, sides); other && *other != onto)
        body = hung(std::move(body), *other, Across(character, body, onto, sides).value_or(onto));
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
    if (const std::optional<std::size_t> other = Across(character, reading.Body, part, sides))
        follows[*other] = true;
    return Refitted(reading.Body, reading.Guess, character.Skeleton, follows);
}

std::vector<Quatf> ClipTurns(const AnatomyCharacter& character, const AnatomyReading& reading, std::size_t part)
{
    const std::int16_t held = reading.Body.Parts[part].HangsFrom;
    if (held == kHangsFromNothing || !reading.Bones[part] || !reading.Bones[static_cast<std::size_t>(held)])
        return {};
    return TurnsAgainst(character.Moments, *reading.Bones[part], *reading.Bones[static_cast<std::size_t>(held)]);
}
