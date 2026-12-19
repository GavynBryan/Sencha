#pragma once

#include <ecs/ComponentAnnotations.h>
#include <math/geometry/3d/Plane.h>

#include <type_traits>

// On a camera entity: a plane the presented eye stays in front of, by at least Distance, whatever
// a shake or a bob moves it by. A Distance of 0 holds nothing. The camera itself never moves.
//
// Runtime-only, like CameraExclusion: the camera policy writes it each frame.
struct SENCHA_COMPONENT("sencha.camera_clearance") CameraClearance
{
    Plane Boundary;
    float Distance = 0.0f;
};

static_assert(std::is_trivially_copyable_v<CameraClearance>,
              "CameraClearance must be trivially copyable to live in ECS chunks");

// `eye`, moved straight out from the boundary as far as `clearance` asks.
[[nodiscard]] Vec3d HoldClear(const CameraClearance& clearance, const Vec3d& eye);

#if !defined(SENCHA_CODEGEN)
#  include <camera/CameraClearance.sencha.h>
#endif
