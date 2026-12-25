#pragma once

#include "authoring/AnatomyBends.h"

#include <cstddef>
#include <string>
#include <vector>

struct AnatomyData;
struct SkeletonData;

struct AnatomyProblem
{
    std::size_t Part = 0;
    std::string Text;   // as a sentence about it
    std::string OnPart; // beside the part itself
};

[[nodiscard]] std::vector<AnatomyProblem> ProblemsOf(const AnatomyData& body, const SkeletonData& skeleton,
                                                     const PosedMoments& moments);
