#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/Transform3d.h>
#include <zone/WorldPartitionIds.h>

class World;
struct CameraComponent;

// The view a camera is drawn with this frame. Its pose is leaned as a tilted crossing
// left it, then moved by its presented shake, bob and tilt and held off its
// CameraClearance. If that moves the eye through
// a link, the pose is carried through it. Its vertical field of view is scaled by its
// presented pulses and held within what the renderer projects.
//
// Render extraction draws from it. Anything laid over the frame, a reticle or a marker,
// reads the same view, so it agrees with the picture rather than with the camera that
// aiming and traces read.
//
// Read it from PresentedFrame; the effects are summed when that is published.
struct PresentedView
{
    Transform3f Pose;
    // Pose measured from the camera: what its PresentationOffset carries to the
    // children that inherit it.
    Transform3f Offset = Transform3f::Identity();
    float FovYRadians = 0.0f;
    // The link the eye was carried through, away from the camera it hangs on, and
    // the end it came out of. An invalid link: the eye stands with its camera.
    LinkId CarriedThrough{};
    DockSide CarriedOutOf = DockSide::A;
};

// `rig` is the camera's PresentationRootOf and `rigAnchor` where it is drawn: the side the
// simulation put it on, which the eye is on unless the step from there to the eye passes
// through a link.
[[nodiscard]] PresentedView PresentCameraView(const World& world,
                                              EntityId camera,
                                              const CameraComponent& component,
                                              float aspect,
                                              const Transform3f& placed,
                                              EntityId rig,
                                              const Vec3d& rigAnchor);
