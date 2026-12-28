#pragma once

#include "authoring/AnatomyBends.h"
#include "authoring/AnatomyNames.h"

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
    // Why the game uses none of the body; none for what it would only do badly.
    std::optional<AnatomyFaultKind> Fault = {};
    PastLimit Past = {}; // which widening its joint mends
};

// One for each part at the most. `used` is what the character's moments use of each part's joint.
[[nodiscard]] std::vector<AnatomyProblem> ProblemsOf(const AnatomyData& body,
                                                     std::span<const std::optional<std::uint16_t>> bones,
                                                     std::span<const UsedBend> used, const PosedMoments& moments);
// "20° past its limit, furthest in Run".
[[nodiscard]] std::string PastLimitText(const PastLimit& past, const PosedMoments& moments);

// Each limit the second joint has moved out, by name where there are several: "40° → 62°", or "leans 30° → 41°".
[[nodiscard]] std::vector<std::string> WideningTexts(const AnatomyJoint& from, const AnatomyJoint& to,
                                                     const LeanNames& leans = {});
