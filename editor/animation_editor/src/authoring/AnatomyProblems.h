#pragma once

#include "authoring/AnatomyBends.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct AnatomyProblem
{
    std::size_t Part = 0;
    std::string Text;   // as a sentence about it
    std::string OnPart; // where the part's name is said already
    bool PastLimit = false; // which widening its joint mends
};

// `used` is what the character's moments use of each part's joint.
[[nodiscard]] std::vector<AnatomyProblem> ProblemsOf(const AnatomyData& body,
                                                     std::span<const std::optional<std::uint16_t>> bones,
                                                     std::span<const UsedBend> used, const PosedMoments& moments);

// Each limit the second joint has moved out, by name where there are several: "40° → 62°", or "leans 30° → 41°".
[[nodiscard]] std::vector<std::string> WideningTexts(const AnatomyJoint& from, const AnatomyJoint& to);
