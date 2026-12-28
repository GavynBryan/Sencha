#pragma once

#include "authoring/AnatomyJointDrawing.h"
#include "handles/ValueHandles.h"

#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class PixelProjection;
struct AnatomyPart;
struct AnatomyReading;
struct PosedCharacter;

// Opens one drag of a part: `set` puts the dragged value into the part as it was when the drag began. Null where the
// body cannot be changed now.
using BeginPartChange =
    std::function<std::unique_ptr<IValueEditTransaction<float>>(std::function<void(AnatomyPart&, float)> set)>;

// What can be dragged on one part: each length of one of its shapes, and the edges of what its joint allows, laid out
// for `view`.
[[nodiscard]] std::vector<ValueHandle> HandlesOfPart(const PosedCharacter& posed, const AnatomyReading& reading,
                                                     std::size_t part, std::size_t shape, const PixelProjection& view,
                                                     const BeginPartChange& begin);
// Which knob of a joint the handle of this key is, if one.
[[nodiscard]] std::optional<JointKnob> JointKnobOfKey(std::string_view key);
