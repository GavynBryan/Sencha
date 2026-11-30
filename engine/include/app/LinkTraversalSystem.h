#pragma once

#include <ecs/EntityId.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/LinkTraversal.h>
#include <physics/CharacterMoverPool.h>
#include <zone/WorldPartitionRuntime.h>

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

class ConsoleRegistry;
class Logger;
class PhysicsWorld;
class ResponsesSystem;
class World;
struct PhysicsContext;
struct PreSimulateContext;

// Runs character link crossings for the characters the bulk physics pass swept,
// and answers what every crossing asks of the world around it: the streaming
// focus, participation leases on both zones while a character straddles, the
// link.crossed event, forced teardown and diagnostics. docs/zone/links.md,
// "Character traversal".
class LinkTraversalSystem
{
public:
    struct Services
    {
        CharacterMoverPool* Movers = nullptr;
        const PhysicsWorld* Physics = nullptr;
        ResponsesSystem* Responses = nullptr;
        // The level's streaming runtime, which changes with the level; null when none.
        std::function<WorldPartitionRuntime*()> Streaming;
        ConsoleRegistry* Console = nullptr;
        Logger* Log = nullptr;
    };

    LinkTraversalSystem(World& world, Services services);

    // After links resolve: resolves crossings whose link went away and decides
    // whether this frame's sweeps are recorded.
    void PreSimulate(PreSimulateContext& ctx);
    // After the bulk character sweep, before sensors observe it.
    void Physics(PhysicsContext& ctx);

    // The bulk pass's recorded sweeps, judged one character at a time.
    void CrossRecordedSweeps();
    // Crossings recorded since the last drain, acted on; a host that steps
    // characters by hand calls it after its own ticks.
    void Drain();
    void ResolveVanishedLinks();

    struct Straddler
    {
        EntityId Entity{};
        LinkId Link{};
        DockSide On = DockSide::A;
        ApertureFrame Frame{};
        ParticipationLeaseId LeaseA{};
        ParticipationLeaseId LeaseB{};
        LinkCrossingRefusal LastRefusal = LinkCrossingRefusal::None;
        bool ReportedLoadFailure = false;
    };

    [[nodiscard]] const std::vector<Straddler>& Straddlers() const { return Straddlers_; }

private:
    Straddler& Track(EntityId entity, LinkId link, DockSide on);
    void Release(Straddler& straddler);
    void Forget(EntityId entity);
    void PollLeases();
    void FollowFocus(const LinkCrossingEvent& commit);
    void Announce(const LinkCrossingEvent& commit);
    void ProbeRecess(const Straddler& straddler);
    void Draw();

    World& Entities;
    Services Host;
    std::vector<Straddler> Straddlers_;
    std::vector<CharacterSweep> Sweeps;
    std::vector<std::pair<LinkId, DockSide>> ReportedRecesses;
    bool Drawing = false;
};
