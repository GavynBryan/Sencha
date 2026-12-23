#pragma once

#include "overlay/EditorOverlayState.h"

#include <math/Vec.h>

#include <vector>

class AcousticMaterials;
class AcousticQuery;
class GameplayTagRegistry;

struct HearingSensor;

// Something asked about: a sound, or a character whose ear is there.
struct MarkedPlace
{
    Vec3d Position;
    const HearingSensor* Ear = nullptr;
};

struct HearingMarks
{
    std::vector<WorldSegmentRequest> Lines;
    std::vector<LabelRequest> Labels;
};

// How a sound at `place` reaches where the query stands: the straight line with what it passes through,
// each way round with its turns, and what each of them takes. One label alone when either end is outside
// the zones asked. For a character it says too how far a sound made where the query stands has to carry for them to hear
// it, by the rule of the game's HearingScan. `surfaces` names what solids are made of, and `materials` says what each stops.
[[nodiscard]] HearingMarks MarkHearing(AcousticQuery& query, const MarkedPlace& place, const GameplayTagRegistry& surfaces,
                                       const AcousticMaterials& materials);
