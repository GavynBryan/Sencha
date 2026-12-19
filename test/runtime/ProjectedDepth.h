#pragma once

#include <math/Mat.h>
#include <math/Vec.h>
#include <render/EyeRelativeViewProjection.h>
#include <render/extract/Camera.h>

#include <array>
#include <cmath>

// The depths the vertex shaders and the rasterizer give a triangle, from the same 32-bit products.
namespace ProjectedDepth
{
using Triangle = std::array<Vec3d, 3>;

inline CameraRenderData LookingAt(const Mat4& projection, const Vec3d& eye, const Vec3d& target)
{
    CameraRenderData camera;
    camera.Position = eye;
    camera.View = Mat4::MakeLookAt(eye, target, Vec3d::Up());
    camera.Projection = projection;
    camera.ViewProjection = camera.Projection * camera.View;
    return camera;
}

// WorldClipPosition in engine/shaders/eye_relative_position.glsli.
inline Vec4 ClipFromEye(const CameraRenderData& camera, const Vec3d& world)
{
    const Vec3d fromEye = world - camera.Position;
    return MakeEyeRelativeViewProjection(camera).Matrix.Transposed() * Vec4{ fromEye.X, fromEye.Y, fromEye.Z, 1.0f };
}

// The sum of the sizes of the terms clip z is added up from: what it rounds in steps of.
inline float ClipDepthTermsSize(const CameraRenderData& camera, const Vec3d& world)
{
    const Mat4 matrix = MakeEyeRelativeViewProjection(camera).Matrix.Transposed();
    const Vec3d fromEye = world - camera.Position;
    return std::abs(matrix[2][0] * fromEye.X) + std::abs(matrix[2][1] * fromEye.Y)
         + std::abs(matrix[2][2] * fromEye.Z) + std::abs(matrix[2][3]);
}

// The depth a rasterizer interpolates across `clip` at `ndc`, from the clip positions as rounded.
inline double Interpolated(const std::array<Vec4, 3>& clip, const Vec2d& ndc)
{
    using Row = Vec<3, double>;
    const auto position = [&](int i) { return Row(clip[i].X, clip[i].Y, clip[i].W); };
    const Row across = position(1).Cross(position(2)) * static_cast<double>(clip[0].Z)
                     + position(2).Cross(position(0)) * static_cast<double>(clip[1].Z)
                     + position(0).Cross(position(1)) * static_cast<double>(clip[2].Z);
    return across.Dot(Row(ndc.X, ndc.Y, 1.0)) / position(0).Dot(position(1).Cross(position(2)));
}

template <typename ClipFunction>
double At(const CameraRenderData& camera, const Triangle& triangle, const Vec2d& ndc, const ClipFunction& clip)
{
    return Interpolated({ clip(camera, triangle[0]), clip(camera, triangle[1]), clip(camera, triangle[2]) }, ndc);
}
} // namespace ProjectedDepth
