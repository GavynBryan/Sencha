#pragma once

#include "map/DecisionParts.h"

#include <cstddef>
#include <string>
#include <vector>

// What one decision comes to, in the parts of the profile that made it.
struct DecisionMoment
{
    // The state the agent is in, and the one it is in afterwards.
    std::size_t From = 0;
    std::size_t To = 0;
    // The exits it takes on the way; none when it stays.
    std::vector<DecisionPart> Taken = {};
    // The tactic it runs then; empty when nothing can.
    std::string Does = {};

    bool operator==(const DecisionMoment&) const = default;
};
