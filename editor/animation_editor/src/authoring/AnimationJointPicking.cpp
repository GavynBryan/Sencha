#include "authoring/AnimationJointPicking.h"

#include "viewport/PixelProjection.h"

std::vector<AnimationJointMarker> ProjectAnimationJoints(std::span<const Mat4> model,
                                                         const PixelProjection& projection)
{
    std::vector<AnimationJointMarker> markers;
    markers.reserve(model.size());
    for (std::size_t j = 0; j < model.size(); ++j)
    {
        const std::optional<ProjectedPoint> at =
            projection.WorldToPixel(model[j].TransformPoint(Vec3d(0.0f, 0.0f, 0.0f)));
        if (at.has_value())
            markers.push_back({ static_cast<std::uint32_t>(j), at->Pixel, at->Depth });
    }
    return markers;
}

std::optional<std::uint32_t> PickAnimationJoint(std::span<const AnimationJointMarker> markers, Vec2d pointer,
                                                float radius)
{
    std::optional<std::uint32_t> picked;
    float best = radius * radius;
    float bestDepth = 0.0f;
    for (const AnimationJointMarker& marker : markers)
    {
        const float distance = (marker.Pixel - pointer).SqrMagnitude();
        if (distance > radius * radius)
            continue;
        if (!picked || distance < best || (distance == best && marker.Depth < bestDepth))
        {
            picked = marker.Joint;
            best = distance;
            bestDepth = marker.Depth;
        }
    }
    return picked;
}
