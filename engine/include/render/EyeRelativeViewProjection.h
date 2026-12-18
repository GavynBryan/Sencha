#pragma once

#include <math/Mat.h>
#include <math/Vec.h>

struct CameraRenderData;

// Matrix is the transpose of the M with M * (world - Eye, 1) == Projection * View * (world, 1),
// ready for a push block or uniform: docs/renderer/shaders.md, "Projecting from the eye".
struct EyeRelativeView
{
    Mat4 Matrix;
    Vec4 Eye;
};

[[nodiscard]] EyeRelativeView MakeEyeRelativeViewProjection(const CameraRenderData& camera);
