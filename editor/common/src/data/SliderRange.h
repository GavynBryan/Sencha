#pragma once

#include <core/metadata/DataSchema.h>

#include <cstdint>
#include <limits>

// What a number's slider runs over. Without a range it has none, and Max is below Min.
struct SliderRange
{
    double Min = 0.0;
    double Max = -1.0;
};

// None unless both limits are given. A maximum no smaller than a 32-bit number's own is its type's, not the author's.
[[nodiscard]] inline SliderRange SliderRangeOf(const DataNumericConstraints& limits)
{
    if (!limits.Minimum || !limits.Maximum || *limits.Maximum >= static_cast<double>(std::numeric_limits<std::int32_t>::max()))
        return {};
    return { .Min = *limits.Minimum, .Max = *limits.Maximum };
}
