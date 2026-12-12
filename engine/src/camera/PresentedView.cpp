#include <camera/PresentedView.h>

#include <camera/CameraBobState.h>
#include <camera/CameraFovScale.h>
#include <camera/CameraShake.h>
#include <camera/CameraTiltState.h>
#include <components/CameraComponent.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <optional>

namespace
{
// The end the eye has passed in through, away from its rig: the first whose
// rectangle the step from `anchor` to `eye` crosses from the front and that shows
// its far side. docs/renderer/linked-views.md, "Choosing views".
std::optional<ResolvedLinkEnd> EndTheEyeIsThrough(const World& world, const Vec3d& anchor, const Vec3d& eye)
{
    const std::span<const ResolvedLink> links = ActiveLinksOf(world);
    if (links.empty() || anchor == eye)
        return std::nullopt;
    const std::optional<LinkEndCrossing> crossing = FirstApertureCrossing(
        links, {}, anchor, eye, ApertureTolerance::RectangleEdge, [](const ResolvedLinkEnd& end) {
            return end.Link != nullptr && end.Participation.Visible && ShowsWayThrough(*end.Link, end.Side);
        });
    if (!crossing)
        return std::nullopt;
    return crossing->End;
}

Transform3f MeasuredFrom(const Transform3f& base, const Transform3f& pose)
{
    return Transform3f{ base.InverseTransformPoint(pose.Position),
                        (base.Rotation.Conjugate() * pose.Rotation).Normalized(), Vec3d::One() };
}
} // namespace

PresentedView PresentCameraView(const World& world,
                                EntityId camera,
                                const CameraComponent& component,
                                const Transform3f& placed,
                                const Vec3d& rigAnchor)
{
    // Presented effects scale the camera's own field of view, never replace it,
    // and move the view rather than the camera.
    CameraViewOffset offset;
    if (const CameraShakeState* shake = world.TryGetResource<CameraShakeState>())
        offset += shake->OffsetFor(camera);
    if (const CameraBobState* bob = world.TryGetResource<CameraBobState>())
        offset += bob->OffsetFor(camera);
    if (const CameraTiltState* tilt = world.TryGetResource<CameraTiltState>())
        offset += tilt->OffsetFor(camera);
    const CameraFovScaleState* fovScale = world.TryGetResource<CameraFovScaleState>();
    PresentedView view{
        .Pose = ApplyCameraViewOffset(placed, offset),
        .Offset = offset.IsIdentity() ? Transform3f::Identity() : CameraViewOffsetTransform(offset),
        .FovYRadians = std::clamp(component.FovYRadians * (fovScale != nullptr ? fovScale->ScaleFor(camera) : 1.0f),
                                  ToRadians(1.0f), ToRadians(179.0f)),
    };
    if (const std::optional<ResolvedLinkEnd> entered = EndTheEyeIsThrough(world, rigAnchor, view.Pose.Position))
    {
        view.Pose = MappingFrom(*entered->Link, entered->Side) * view.Pose;
        view.Offset = MeasuredFrom(placed, view.Pose);
        view.CarriedThrough = entered->Link->Id;
        view.CarriedOutOf = OtherSide(entered->Side);
    }
    return view;
}
