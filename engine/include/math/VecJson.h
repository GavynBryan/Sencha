#pragma once

#include <core/json/JsonValue.h>
#include <math/Vec.h>

// Of a list its schema has already found to be three numbers.
[[nodiscard]] inline Vec3d ReadVec3(const JsonValue& value)
{
    const JsonValue::Array& xyz = value.AsArray();
    return Vec3d(static_cast<float>(xyz[0].AsNumber()), static_cast<float>(xyz[1].AsNumber()),
                 static_cast<float>(xyz[2].AsNumber()));
}
