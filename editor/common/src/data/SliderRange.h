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

// None unless both limits are given. Limits that are only what the number's type can hold are no use to a slider.
[[nodiscard]] inline SliderRange SliderRangeOf(const DataNumericConstraints& limits)
{
    if (!limits.Minimum || !limits.Maximum
        || *limits.Maximum - *limits.Minimum >= static_cast<double>(std::numeric_limits<std::int32_t>::max()))
        return {};
    return { .Min = *limits.Minimum, .Max = *limits.Maximum };
}
