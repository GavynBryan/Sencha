#pragma once

#include <render/EditorLineSegment.h>

#include <vector>

struct AcousticZone;

// A zone's acoustics as lines: each opening's rectangle with a tick out of the side its normal
// leaves by, coloured by how much of the rectangle is open, and each node's centre joined to its
// openings.
[[nodiscard]] std::vector<EditorLineSegment> AcousticLines(const AcousticZone& zone);
