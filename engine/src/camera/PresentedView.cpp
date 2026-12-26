#include <camera/PresentedView.h>

#include <camera/CameraBobState.h>
#include <camera/CameraClearance.h>
#include <camera/CameraFovScale.h>
#include <camera/CameraRightingState.h>
#include <camera/CameraShake.h>
#include <camera/CameraTiltState.h>
#include <components/CameraComponent.h>
#include <ecs/World.h>
#include <math/Angle.h>
#include <world/transform/TransformHistory.h>
#include <zone/RecentLinkExits.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <optional>

namespace
{
// The end the eye has passed in through, away from its rig: the first whose
// rectangle the step from `anchor` to `eye` crosses from the front and that shows
// its far side to the rig. docs/renderer/linked-views.md, "Choosing views".
std::optional<ResolvedLinkEnd> EndTheEyeIsThrough(const World& world, EntityId rig, const Vec3d& anchor,
                                                  const Vec3d& eye)
{
    const std::span<const ResolvedLink> links = ActiveLinksOf(world);
    if (links.empty() || anchor == eye)
        return std::nullopt;
    const RecentLinkExits* exits = world.TryGetResource<RecentLinkExits>();
    const std::optional<LinkEndCrossing> crossing = FirstApertureCrossing(
        links, {}, anchor, eye, ApertureTolerance::RectangleEdge, [&](const ResolvedLinkEnd& end) {
            return end.Link != nullptr && end.Participation.Visible
                && IsOpenTo(*end.Link, end.Side, rig, LinkEntry::Shown, exits);
        });
    if (!crossing)
        return std::nullopt;
    return crossing->End;
}
} // namespace

PresentedView PresentCameraView(const World& world,
                                EntityId camera,
                                const CameraComponent& component,
                                float aspect,
                                const Transform3f& placed,
                                EntityId rig,
                                const Vec3d& rigAnchor)
{
    // Presented effects scale the camera's own field of view, never replace it,
    // and move the view rather than the camera.
    const CameraRightingState* righting = world.TryGetResource<CameraRightingState>();
    const PoseLean lean = righting != nullptr ? righting->LeanFor(camera) : PoseLean{};
    CameraViewOffset offset;
    if (const CameraShakeState* shake = world.TryGetResource<CameraShakeState>())
        offset += shake->OffsetFor(camera);
    if (const CameraBobState* bob = world.TryGetResource<CameraBobState>())
        offset += bob->OffsetFor(camera);
    if (const CameraTiltState* tilt = world.TryGetResource<CameraTiltState>())
        offset += tilt->OffsetFor(camera);
    const CameraFovScaleState* fovScale = world.TryGetResource<CameraFovScaleState>();
    PresentedView view{
        .Pose = ApplyCameraViewOffset(lean.IsSettled() ? placed : LeanedPose(placed, lean), offset),
        .FovYRadians = std::clamp(component.FovYRadians * (fovScale != nullptr ? fovScale->ScaleFor(camera) : 1.0f),
                                  ToRadians(1.0f), ToRadians(179.0f)),
    };
    const CameraClearance* clearance = world.TryGetIfRegistered<CameraClearance>(camera);
    const Vec3d moved = view.Pose.Position;
    if (clearance != nullptr)
        view.Pose.Position = HoldClear(*clearance,
                                       NearPlaneReach(component, view.FovYRadians, aspect, view.Pose.Rotation,
                                                      clearance->Boundary.Normal),
                                       moved);
    const bool held = view.Pose.Position != moved;
    const std::optional<ResolvedLinkEnd> entered = EndTheEyeIsThrough(world, rig, rigAnchor, view.Pose.Position);
    if (entered)
    {
        view.Pose = MappingFrom(*entered->Link, entered->Side) * view.Pose;
        view.CarriedThrough = entered->Link->Id;
        view.CarriedOutOf = OtherSide(entered->Side);
    }
    if (entered || held || !lean.IsSettled())
        view.Offset = MeasuredFrom(placed, view.Pose);
    else if (!offset.IsIdentity())
        view.Offset = CameraViewOffsetTransform(offset);
    return view;
}
