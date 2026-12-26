#pragma once

#include "handles/ValueHandles.h"

#include <functional>
#include <memory>
#include <vector>

struct AnatomyPart;
struct AnatomyReading;
struct PosedCharacter;

// Opens one drag of a part: `set` puts the dragged value into the part as it was when the drag began. Null where the
// body cannot be changed now.
using BeginPartChange =
    std::function<std::unique_ptr<IValueEditTransaction<float>>(std::function<void(AnatomyPart&, float)> set)>;

// What can be dragged on one part: each length of one of its shapes, and the edges of what its joint allows.
[[nodiscard]] std::vector<ValueHandle> HandlesOfPart(const PosedCharacter& posed, const AnatomyReading& reading,
                                                     std::size_t part, std::size_t shape,
                                                     const BeginPartChange& begin);
