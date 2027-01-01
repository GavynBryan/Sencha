#pragma once

#include <ecs/EntityId.h>
#include <math/Vec.h>
#include <time/FrameClock.h>
#include <world/GravityFrame.h>

#include <cstdint>
#include <functional>
#include <utility>

class AuthoredQueryDispatcher;
class Logger;
class LoggingProvider;
class ConsoleRegistry;
class StoragePartitionSet;
class VerbDispatcher;
class World;
struct FixedLogicContext;

// Where a point really is that an actor holds, and which way something falls that they let go of there.
struct AbilityHeldPoint
{
    Vec3d Point = Vec3d::Zero();
    ::GravityFrame GravityFrame{};
};

using AbilityHeldPointFn = std::function<AbilityHeldPoint(const World&, EntityId actor, const Vec3d& point)>;

// What an ability's operations reach. A null dispatcher answers every invoke, lease
// or query Unavailable, which the trace records.
struct AbilityHost
{
    VerbDispatcher* Verbs = nullptr;
    AuthoredQueryDispatcher* Queries = nullptr;
    // Registers ability.step_budget and ability.present_linger_ticks; null keeps
    // the defaults.
    ConsoleRegistry* Console = nullptr;
    // Whether this host presents what abilities do: it runs the presenter.
    bool Presents = false;
    // Where a grant whose binding names something this World does not know is
    // reported, once each time the bindings are resolved; null reports nothing.
    LoggingProvider* Logging = nullptr;
    // Finds a point that may be through a link's opening. With none it is where it was given, and things fall there as
    // the actor does.
    AbilityHeldPointFn FindHeldPoint{};
    // An entity's NetEntityId, the same on every machine of a session, or zero. Without it a cue a client guessed at an
    // entity is shown again when the authority's word for it comes.
    std::function<std::uint64_t(EntityId)> NameOnTheWire{};
};

struct AbilitySettings
{
    // Transitions one record may take in one tick before it ends StepBudget.
    std::uint32_t StepBudget = 8;
    // How long an ended record lingers for presentation.
    std::uint32_t LingerTicks = 8;
};

// The ability pass, once per fixed tick where the simulation is authoritative:
// sweep, input, requests, advance, linger (docs/gameplay/abilitykit.md, "Runtime").
class AbilitySystem
{
public:
    explicit AbilitySystem(AbilityHost host = {});

    void FixedLogic(FixedLogicContext& ctx);

    [[nodiscard]] AbilitySettings& Settings() { return Values; }
    void SetFindHeldPoint(AbilityHeldPointFn find) { Host.FindHeldPoint = std::move(find); }

private:
    AbilityHost Host;
    Logger* TagOverflowLog = nullptr;
    AbilitySettings Values;
};

// One pass outside a schedule, for tests and tools; null partitions run every actor.
void RunAbilityPass(World& world, const AbilityHost& host, const FixedSimTime& now,
                    const StoragePartitionSet* partitions = nullptr, const AbilitySettings& settings = {});
