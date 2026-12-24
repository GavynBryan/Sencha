#pragma once

#include <controller/LookOrientation.h>
#include <ecs/Query.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <movement/MovementIntent.h>
#include <world/transform/TransformComponents.h>

#include <optional>

#include <math/Vec.h>
#include <math/geometry/3d/AimAngles.h>
#include <pawn/PawnSteeringSystem.h>

class EngineSchedule;
class Logger;
struct FixedLogicContext;
class SystemOrder;
struct OrbitCameraState;

// Third-person steering: pushing the stick up runs away from the orbit camera,
// whichever way the body happens to be facing, and the body turns to face where
// it runs. Both halves are pure so they can be tested on their own; the system
// applies them to every controlled body each tick, from the game's
// MovementInputBinding. The orbit, the wish and the yaw a body faces are all in the
// body's gravity frame (world/GravityFrame.h).

// The aim a body is steered along: the orbit's yaw, and its pitch from where it rests, so
// that a swimmer seen from the usual height swims level.
[[nodiscard]] AimAngles SteeringAimOf(const OrbitCameraState& orbit);

// The yaw a body should face to run along `wish`, or `current` when there is
// nothing to face.
[[nodiscard]] float FacingYawFor(const Vec3d& wish, float current);

struct OrbitSteeringSystem
{
    UnboundSteeringNotice Unbound;

    static void Order(SystemOrder& order);
    void FixedLogic(FixedLogicContext& ctx);

private:
    std::optional<Query<Write<MovementIntent>, Write<LocalTransform>, Read<GameplayTagContainer>>> Steer;
};

// Registers the steering, with the logger it warns through.
OrbitSteeringSystem& RegisterOrbitSteering(EngineSchedule& schedule, Logger& log);
