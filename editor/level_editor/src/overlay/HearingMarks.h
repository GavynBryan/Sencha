#pragma once

#include "overlay/EditorOverlayState.h"

#include <math/Vec.h>

#include <vector>

class AcousticMaterials;
class AcousticQuery;
class GameplayTagRegistry;

struct HearingMarks
{
    std::vector<WorldSegmentRequest> Lines;
    std::vector<LabelRequest> Labels;
};

// How a sound at `sound` reaches where the query stands: the straight line with what it passes through,
// each way round with its turns, and what each of them takes. One label alone when either end is outside
// the zones asked. `surfaces` names what solids are made of, and `materials` says what each stops.
[[nodiscard]] HearingMarks MarkHearing(AcousticQuery& query, const Vec3d& sound, const GameplayTagRegistry& surfaces,
                                       const AcousticMaterials& materials);
