#pragma once

#include <controller/LookOrientation.h>
#include <core/text/InlineString.h>
#include <ecs/CachedQuery.h>
#include <logic/decision/DecisionAgent.h>
#include <logic/decision/TargetAim.h>
#include <math/geometry/3d/AimAngles.h>
#include <perception/ObservationMemory.h>
#include <world/transform/TransformComponents.h>

#include <optional>
#include <string_view>
#include <vector>

class EngineSchedule;
class Logger;
class LoggingProvider;
class PhysicsWorld;
class ProjectileSystem;
class SystemOrder;
struct FixedLogicContext;
struct FixedSimTime;

// Turns the look of every TargetAim entity, on the authority. docs/gameplay/target-aim.md.
class TargetAimSystem
{
public:
    // Finds the projectiles in `schedule` at Init, as the engine registers them after a game's own systems.
    TargetAimSystem(const PhysicsWorld& physics, const EngineSchedule& schedule, Logger& log);

    static void Order(SystemOrder& order);
    void Init();
    void FixedLogic(FixedLogicContext& ctx);

private:
    struct Aimer;
    // How the thing it aims for flies. One with no speed is there at once.
    struct Flight
    {
        InlineString<192> Projectile;
        float Speed = 0.0f;
        float GravityScale = 0.0f;
    };

    [[nodiscard]] Flight FlightOf(const InlineString<192>& projectile);
    // Where it wants to look; none leaves its look as it is.
    [[nodiscard]] std::optional<AimAngles> Wanted(const Aimer& aimer, const TargetAim& aim,
                                                  const ObservationMemoryEntry* target, const FixedSimTime& time);
    [[nodiscard]] AimAngles AimAtTarget(const Aimer& aimer, const TargetAim& aim, const ObservationMemoryEntry& target);

    const PhysicsWorld& Physics;
    const EngineSchedule& Schedule;
    Logger& Log;
    const ProjectileSystem* Projectiles = nullptr;
    std::vector<Flight> Flights;
    CachedQuery<Query<Write<TargetAim>, Read<DecisionAgent>, Read<ObservationMemory>, Read<WorldTransform>,
                      Write<LookOrientation>>>
        Aiming;
};

// Call after RegisterPhysics, in a game that calls RegisterPerception too. A game's system that runs
// DecisionAgents orders itself before TargetAimSystem.
void RegisterTargetAim(EngineSchedule& schedule, LoggingProvider& logging);
