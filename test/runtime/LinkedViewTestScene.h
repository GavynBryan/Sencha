#pragma once

#include <math/Angle.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <render/CameraProjection.h>
#include <render/extract/Camera.h>
#include <zone/ResolvedLinks.h>

// The eyes and links the linked-view tests are built from: no World, the values
// the resolved links and the presented camera would publish.
namespace LinkedViewTestScene
{
inline constexpr float kNear = 0.1f;
inline constexpr float kFar = 500.0f;

inline Transform3f Pose(Vec3d position, float yawDegrees, float pitchDegrees = 0.0f)
{
    return Transform3f{ position,
                        Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(yawDegrees))
                            * Quatf::FromAxisAngle(Vec3d::Right(), ToRadians(pitchDegrees)),
                        Vec3d::One() };
}

inline CameraRenderData Eye(Vec3d position, float yawDegrees, float pitchDegrees = 0.0f)
{
    CameraRenderData eye;
    eye.View = Pose(position, yawDegrees, pitchDegrees).ToMat4().AffineInverse();
    eye.Projection = MakeVulkanPerspective(ToRadians(70.0f), 16.0f / 9.0f, kNear, kFar);
    eye.ViewProjection = eye.Projection * eye.View;
    eye.Position = position;
    eye.ViewFrustum = Frustum::FromViewProjection(eye.ViewProjection);
    return eye;
}

// An aperture whose front faces along `yawDegrees` turned from -Z.
inline ApertureFrame Aperture(Vec3d position, float yawDegrees, Vec2d half = Vec2d{ 1.0f, 1.5f })
{
    return MakeApertureFrame(Pose(position, yawDegrees), half);
}

inline ResolvedLink Link(std::uint64_t id, const ApertureFrame& a, const ApertureFrame& b,
                         StoragePartitionId partitionA, StoragePartitionId partitionB,
                         std::uint32_t directions = DockDirectionBoth)
{
    ResolvedLink link;
    link.Id = LinkId{ id };
    link.FrameA = a;
    link.FrameB = b;
    link.AToB = ApertureMapping(a, b);
    link.BToA = ApertureMapping(b, a);
    link.Directions = directions;
    link.Upright = true;
    link.PartitionA = partitionA;
    link.PartitionB = partitionB;
    link.ZoneA = ZoneId{ static_cast<std::uint64_t>(partitionA.Value) + 0x100u };
    link.ZoneB = ZoneId{ static_cast<std::uint64_t>(partitionB.Value) + 0x100u };
    link.ParticipationA.Visible = true;
    link.ParticipationB.Visible = true;
    return link;
}
} // namespace LinkedViewTestScene
