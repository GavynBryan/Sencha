#pragma once

#include <math/Mat.h>
#include <math/Vec.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class PixelProjection;

struct AnimationJointMarker
{
    std::uint32_t Joint = 0;
    Vec2d Pixel = {};
    float Depth = 0.0f;
};

// Joints behind the eye are left out.
[[nodiscard]] std::vector<AnimationJointMarker> ProjectAnimationJoints(std::span<const Mat4> model,
                                                                       const PixelProjection& projection);

// Nearest marker within `radius` pixels; ties go to the one nearer the eye.
[[nodiscard]] std::optional<std::uint32_t> PickAnimationJoint(std::span<const AnimationJointMarker> markers,
                                                              Vec2d pointer, float radius);
