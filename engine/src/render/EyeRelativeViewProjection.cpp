#include <render/EyeRelativeViewProjection.h>

#include <render/extract/Camera.h>

EyeRelativeView MakeEyeRelativeViewProjection(const CameraRenderData& camera)
{
    const Mat4& viewProjection = camera.ViewProjection;
    const Vec3d& eye = camera.Position;
    const Vec4 atEye = viewProjection * Vec4{ eye.X, eye.Y, eye.Z, 1.0f };
    Mat4 matrix = viewProjection;
    for (int row = 0; row < 4; ++row)
        matrix[row][3] = atEye[row];
    return { matrix.Transposed(), Vec4{ eye.X, eye.Y, eye.Z, 0.0f } };
}
