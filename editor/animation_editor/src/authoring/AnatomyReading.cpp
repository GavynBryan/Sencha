#include "authoring/AnatomyReading.h"

#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyCharacter.h"

#include <anim/SkeletonJointNames.h>

#include <algorithm>
#include <utility>

namespace
{
// Of a guess's flesh, the share a body's shapes may cover before it is no longer offered.
constexpr float kAlreadyCovered = 0.5f;
constexpr std::size_t kCoverSamples = 100;

bool IsInBody(const AnatomyCharacter& character, const AnatomyReading& reading, const Vec3d& point)
{
    for (std::size_t part = 0; part < reading.Body.Parts.size(); ++part)
    {
        if (!reading.Bones[part])
            continue;
        const Vec3d inBone = character.Bound[*reading.Bones[part]].InverseTransformPoint(point);
        for (const AnatomyShape& shape : reading.Body.Parts[part].Shapes)
            if (CollisionShapeDistance(shape.Shape, inBone) <= kFitSlack)
                return true;
    }
    return false;
}

bool IsCovered(const AnatomyCharacter& character, const AnatomyReading& reading, const AnatomyGuess& guess)
{
    const std::size_t step = guess.Points.size() / kCoverSamples + 1;
    std::size_t looked = 0;
    std::size_t covered = 0;
    for (std::size_t point = 0; point < guess.Points.size(); point += step, ++looked)
        covered += IsInBody(character, reading, character.Flesh.Positions[guess.Points[point]]) ? 1u : 0u;
    return static_cast<float>(covered) > kAlreadyCovered * static_cast<float>(looked);
}

std::vector<bool> UntouchedParts(const AnatomyCharacter& character, const AnatomyData& body,
                                 std::span<const AnatomyFit> fits)
{
    std::vector<bool> untouched;
    for (std::size_t part = 0; part < body.Parts.size(); ++part)
        untouched.push_back(IsAsGuessed(body, part, character.Skeleton, fits));
    return untouched;
}
} // namespace

const AnatomyProblem* AnatomyReading::ProblemOf(std::size_t part) const
{
    const auto found = std::ranges::find(Problems, part, &AnatomyProblem::Part);
    return found != Problems.end() ? &*found : nullptr;
}

std::vector<std::uint16_t> AnatomyReading::ChangedBones() const
{
    std::vector<std::uint16_t> bones;
    for (std::size_t part = 0; part < AsGuessed.size(); ++part)
        if (!AsGuessed[part] && Bones[part])
            bones.push_back(*Bones[part]);
    return bones;
}

bool AnatomyReading::HangsAgainstSkeleton(const AnatomyCharacter& character, std::size_t part) const
{
    const std::int16_t held = Body.Parts[part].HangsFrom;
    if (held == kHangsFromNothing || !Bones[part] || !Bones[static_cast<std::size_t>(held)])
        return false;
    const auto above = static_cast<std::int32_t>(*Bones[static_cast<std::size_t>(held)]);
    // The guess has followed bones that are part of another, as a collarbone is of the chest.
    if (const std::optional<std::size_t> guess = Guess.PartOn(*Bones[part]);
        guess && Guess.Parts[*guess].HangsFrom != kHangsFromNothing
        && Guess.Parts[static_cast<std::size_t>(Guess.Parts[*guess].HangsFrom)].Bone == above)
        return Guess.Parts[*guess].AgainstSkeleton;
    std::int32_t bone = *Bones[part];
    while (bone >= 0 && bone != above)
        bone = character.Skeleton.Joints[static_cast<std::size_t>(bone)].ParentIndex;
    return bone < 0;
}

AnatomyReading ReadBody(const AnatomyCharacter& character, AnatomyData body, std::size_t fineness,
                        const AnatomyReading* last)
{
    AnatomyReading reading;
    reading.Body = std::move(body);
    const SkeletonJointNames names(character.Skeleton);
    for (const AnatomyPart& part : reading.Body.Parts)
    {
        const SkeletonJointNames::Match bone = names.Find(part.Bone);
        reading.Bones.push_back(bone.Result == SkeletonJointNames::Status::Found ? std::optional(bone.Joint)
                                                                                 : std::nullopt);
    }
    for (std::size_t part = 0; part < reading.Body.Parts.size(); ++part)
        reading.Across.push_back(OppositePart(reading.Body, character.Skeleton, character.Bound, part));
    reading.AsGuessed = UntouchedParts(character, reading.Body, character.Fits);
    reading.Fineness = fineness;
    reading.Around = reading.ChangedBones();
    if (reading.Around.empty())
        reading.Guess = character.Fits[fineness];
    else
    {
        const bool same = last != nullptr && last->Fineness == fineness && last->Around == reading.Around;
        reading.Guess = same ? last->Guess : GuessWith(character, fineness, reading.Around);
        // A part kept while others were set apart is as guessed too, if its bone would have had one without them.
        const std::vector<bool> around = UntouchedParts(character, reading.Body, std::span(&reading.Guess, 1));
        for (std::size_t part = 0; part < around.size(); ++part)
            if (around[part] && reading.Bones[part] && character.Fits[fineness].PartOn(*reading.Bones[part]))
                reading.AsGuessed[part] = true;
    }
    reading.Used = BendsUsed(reading.Body, reading.Bones, character.Moments);
    reading.Problems = ProblemsOf(reading.Body, reading.Bones, reading.Used, character.Moments);
    for (std::size_t guess = 0; guess < reading.Guess.Parts.size(); ++guess)
    {
        const std::uint16_t bone = reading.Guess.Parts[guess].Bone;
        if (std::ranges::find(reading.Bones, std::optional(bone)) == reading.Bones.end()
            && !IsCovered(character, reading, reading.Guess.Parts[guess]))
            reading.Ghosts.push_back(guess);
    }
    return reading;
}
