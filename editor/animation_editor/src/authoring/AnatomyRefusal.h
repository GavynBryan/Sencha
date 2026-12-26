#pragma once

#include <string>

struct AnatomyData;

// Why a change is not made, as somebody is told; empty for one that is: it takes the body past what one holds, or brings
// in what the game refuses it for. A body in pieces or with no parts is let be, since its card leads out of either.
[[nodiscard]] std::string WhyRefused(const AnatomyData& before, const AnatomyData& after);
