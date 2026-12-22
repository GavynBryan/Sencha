#pragma once

#include <controller/LookOrientation.h>
#include <ecs/Query.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <math/geometry/3d/AimAngles.h>
#include <movement/MovementIntent.h>

#include <optional>
#include <string_view>

class EngineSchedule;
class Logger;
class SystemOrder;
class World;
struct FixedLogicContext;
struct InputActionView;
struct MovementInputBinding;

// One body's intent from this tick's actions: the move along `aim`, a jump on
// the authored moment (for as long as it is held while swimming), and crouch
// while held.
void SteerFromActions(MovementIntent& intent, const AimAngles& aim, const InputActionView& input,
                      const MovementInputBinding& binding, bool swims);

// Whether `entity` is swimming this tick.
[[nodiscard]] bool IsSwimming(const World& world, EntityId entity);

// Says once that a body is under control and the game set no
// MovementInputBinding, so nobody wonders why the keys do nothing.
struct UnboundSteeringNotice
{
    Logger* Log = nullptr;
    bool Said = false;

    void Say(std::string_view system);
};

// For the Order of a game's rule over steered intent, such as a stance that
// slows the walk: after the engine's steering, before movement and before the
// command a client sends is captured.
void OrderSteeringRule(SystemOrder& order);

//=============================================================================
// PawnSteeringSystem
//
// First-person steering: every body the movement vocabulary marks as
// controlled steers from its own input source along its own LookOrientation,
// so the player here and each peer whose commands arrived move by their own
// keys. The actions are the game's MovementInputBinding.
//=============================================================================
struct PawnSteeringSystem
{
    UnboundSteeringNotice Unbound;

    static void Order(SystemOrder& order);
    void FixedLogic(FixedLogicContext& ctx);

private:
    std::optional<Query<Write<MovementIntent>, Read<GameplayTagContainer>, Read<LookOrientation>>> Steer;
};

// Registers the steering, with the logger it warns through.
PawnSteeringSystem& RegisterPawnSteering(EngineSchedule& schedule, Logger& log);
