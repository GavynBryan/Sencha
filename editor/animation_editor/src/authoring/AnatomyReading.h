#pragma once

#include "authoring/AnatomyBends.h"
#include "authoring/AnatomyFit.h"
#include "authoring/AnatomyProblems.h"

#include <anatomy/AnatomyData.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

struct AnatomyCharacter;

// A body against the character it is for: which bone each part is on, what is only the guess's so far, what the
// guess offers besides, and what is wrong.
struct AnatomyReading
{
    AnatomyData Body;
    // One for each part. None where the skeleton has no such bone.
    std::vector<std::optional<std::uint16_t>> Bones;
    // The part across the middle from each, where there is one.
    std::vector<std::optional<std::size_t>> Across;
    // Parts nobody has changed since they were guessed.
    std::vector<bool> AsGuessed;
    // What the character's clips use of each one's joint.
    std::vector<UsedBend> Used;
    std::vector<AnatomyProblem> Problems;
    AnatomyFit Guess;
    // What it was made at and around.
    std::size_t Fineness = 0;
    std::vector<std::uint16_t> Around;
    // Of Guess::Parts, those whose flesh no part of the body has.
    std::vector<std::size_t> Ghosts;

    [[nodiscard]] const AnatomyProblem* ProblemOf(std::size_t part) const;
    // The bones of the parts changed by hand, which a guess is made around.
    [[nodiscard]] std::vector<std::uint16_t> ChangedBones() const;
    // Whether a part hangs from one its bone does not come from.
    [[nodiscard]] bool HangsAgainstSkeleton(const AnatomyCharacter& character, std::size_t part) const;
};

// `last` is an earlier reading of the same character, whose guess is taken over where it is still the one.
[[nodiscard]] AnatomyReading ReadBody(const AnatomyCharacter& character, AnatomyData body, std::size_t fineness,
                                      const AnatomyReading* last = nullptr);
