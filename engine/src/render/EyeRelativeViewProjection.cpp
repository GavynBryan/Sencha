#include <render/EyeRelativeViewProjection.h>

#include <render/CameraProjection.h>
#include <render/extract/Camera.h>

EyeRelativeView MakeEyeRelativeViewProjection(const CameraRenderData& camera)
{
    const Vec3d& eye = camera.Position;
    return { (camera.Projection * ViewRotation(camera.View)).Transposed(), Vec4{ eye.X, eye.Y, eye.Z, 0.0f } };
}
