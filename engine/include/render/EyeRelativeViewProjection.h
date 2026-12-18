#pragma once

#include <math/Mat.h>
#include <math/Vec.h>

// Takes a world position less `eye` to the clip position `viewProjection` gives the
// world position: docs/renderer/shaders.md, "Projecting from the eye".
[[nodiscard]] inline Mat4 MakeEyeRelativeViewProjection(const Mat4& viewProjection, const Vec3d& eye)
{
    const Vec4 atEye = viewProjection * Vec4{ eye.X, eye.Y, eye.Z, 1.0f };
    Mat4 result = viewProjection;
    for (int row = 0; row < 4; ++row)
        result[row][3] = atEye[row];
    return result;
}
