#pragma once

#include <ecs/ComponentAnnotations.h>
#include <math/Quat.h>
#include <math/geometry/3d/Plane.h>

#include <type_traits>

struct CameraComponent;

// On a camera entity: while Held, a plane the presented eye and its near plane stay in front of.
// Runtime-only: the camera policy writes it each frame. docs/gameplay/camera.md.
struct SENCHA_COMPONENT("sencha.camera_clearance") CameraClearance
{
    Plane Boundary;
    bool Held = false;
};

static_assert(std::is_trivially_copyable_v<CameraClearance>,
              "CameraClearance must be trivially copyable to live in ECS chunks");

// How far the near plane's corners go from the eye, along the unit vector `towards` or against it:
// 7.5 cm upwards for the default camera held level, and twice that pitched or rolled.
[[nodiscard]] float NearPlaneReach(const CameraComponent& camera, float fovYRadians, float aspect,
                                   const Quatf& turn, const Vec3d& towards);

// `eye`, moved straight out from the boundary until it is `distance` in front of it.
[[nodiscard]] Vec3d HoldClear(const CameraClearance& clearance, float distance, const Vec3d& eye);

#if !defined(SENCHA_CODEGEN)
#  include <camera/CameraClearance.sencha.h>
#endif
