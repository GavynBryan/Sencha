#pragma once

#include <app/BodyLinkCrossing.h>
#include <debug/DebugLineDrawing.h>
#include <ecs/EntityId.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <movement/LinkCrossingLog.h>
#include <physics/CharacterMoverPool.h>
#include <zone/WorldPartitionRuntime.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

class AuthoredEventDispatcher;
class BodiesAtApertures;
class BodyCarrySystem;
class ConsoleRegistry;
class Logger;
class PhysicsWorld;
class RigidBodyBinding;
class RuntimeWorld;
class SeatSystem;
class World;
struct FixedLogicContext;
struct PhysicsContext;
struct PreSimulateContext;

// Crosses links for the bodies the physics step moved and the characters the bulk pass
// swept, and answers each crossing's focus, leases, event, forced teardown and diagnostics:
// docs/zone/links.md, "Character traversal" and "Bodies".
class LinkTraversalSystem
{
public:
    struct Services
    {
        CharacterMoverPool* Movers = nullptr;
        const PhysicsWorld* Physics = nullptr;
        // Says whose static bodies already stand when a link resolves; null builds sets in the physics phase only.
        const RigidBodyBinding* Bodies = nullptr;
        BodiesAtApertures* AtApertures = nullptr;
        SeatSystem* Seats = nullptr;
        BodyCarrySystem* Carry = nullptr;
        AuthoredEventDispatcher* Events = nullptr;
        // The level's streaming runtime, which changes with the level; null when none.
        std::function<WorldPartitionRuntime*()> Streaming;
        ConsoleRegistry* Console = nullptr;
        Logger* Log = nullptr;
    };

    LinkTraversalSystem(RuntimeWorld& runtime, Services services);

    // After links resolve: decides which links have local collision sets and
    // whether this frame's sweeps are recorded, of characters and of bodies.
    void PreSimulate(PreSimulateContext& ctx);
    // At the head of each tick, before movement: resolves crossings whose link went away.
    void FixedLogic(FixedLogicContext& ctx);
    // After the bulk character sweep, before sensors observe it. A carry follows what crossed before the crossings
    // are answered.
    void Physics(PhysicsContext& ctx);

    // The bulk pass's recorded sweeps, judged one character at a time.
    void CrossRecordedSweeps();
    // Has the physics step look for bodies and characters at the ends of every link, resolved or waiting.
    void WatchApertures();
    // The dynamic bodies the last step took through an aperture.
    void CrossBodies();
    // Crossings recorded since the last drain, acted on; a host that steps
    // characters by hand calls it after its own ticks.
    void Drain();
    // The zone changes recorded crossings were admitted for, made in the tick that crossed.
    void MoveCrossed();
    void ResolveVanishedLinks();
    // Requests sets for a link that became active with both zones in Physics, and
    // removes them from one that stopped being active or lost either zone's Physics.
    // Between zones whose static bodies stand, they are built here, before the frame's first tick.
    void ReconcileLocalCollision();
    // Lets each straddler learn that its lease was lost or its zone failed to load.
    void PollLeases();
    // After the drain, on the authority: moves a character that has stood behind the
    // plane it entered, in the rim band, for StrandedTicks to the nearest pose in front
    // with room for its capsule.
    void RescueStranded();

    // Half a second at 60 Hz: far longer than a walk through the rim band takes, so only
    // a character that stopped there is moved.
    static constexpr int StrandedTicks = 30;

    struct Straddler
    {
        EntityId Entity{};
        LinkId Link{};
        DockSide On = DockSide::A;
        ApertureFrame Frame{};
        ParticipationLeaseId LeaseA{};
        ParticipationLeaseId LeaseB{};
        CrossingRefusal LastRefusal = CrossingRefusal::None;
        int TicksBehind = 0;
        bool ReportedLoadFailure = false;
    };

    [[nodiscard]] const std::vector<Straddler>& Straddlers() const { return Straddlers_; }
    [[nodiscard]] const BodyCrossingStats& BodyStats() const { return BodyStats_; }

private:
    enum class ApertureReport : std::uint8_t
    {
        CentreBehind,
        ReverseHeld,
        ExitBlocked,
        Rescue,
    };

    // Which apertures each diagnostic has named; every one logs once per aperture.
    class ReportedApertures
    {
    public:
        [[nodiscard]] bool Named(ApertureReport report, LinkId link, DockSide side) const;
        void Name(ApertureReport report, LinkId link, DockSide side);
        // Names the aperture; false when it was already named.
        bool First(ApertureReport report, LinkId link, DockSide side);

    private:
        struct Entry
        {
            ApertureReport Report;
            LinkId Link;
            DockSide Side;
            bool operator==(const Entry&) const = default;
        };
        std::vector<Entry> Entries;
    };

    // Nothing a link left behind is still to undo: no straddler, held sets, recorded sweeps or drawn lines.
    [[nodiscard]] bool Idle() const;
    Straddler& Track(EntityId entity, LinkId link, DockSide on);
    void Release(Straddler& straddler);
    void Forget(EntityId entity);
    void PutInFrontOfTheWall(const Straddler& straddler);
    void FollowFocus(const LinkCrossingEvent& commit);
    // After a replay moved an entity across a link from where its live ticks had it.
    void FollowFocusAfterReplay(EntityId entity);
    void ReportCentreBehind(const LinkCrossingEvent& event);
    void ReportReverseHeld(const LinkCrossingEvent& event);
    void ReportExitBlocked(const LinkCrossingEvent& event);
    void ReportRescue(const Straddler& straddler, bool moved);
    [[nodiscard]] WorldPartitionRuntime* CurrentStreaming();
    void Announce(const LinkCrossingEvent& commit);
    void Draw();

    RuntimeWorld& Runtime;
    World& Entities;
    Services Host;
    std::vector<Straddler> Straddlers_;
    BodyCrossingStats BodyStats_;
    // This drain's replayed commits, read by a reconcile later in the same batch.
    std::vector<LinkCrossingEvent> ReplayedArrivals;
    ReportedApertures Reported;
    // The runtime epoch the straddlers' leases came from; zero for none.
    std::uint64_t LeasedEpoch = 0;
    DebugLineDrawing Lines;
};

struct ResolvedLink;

// link.crossed, the character as instigator, at both of the link's apertures.
void AnnounceLinkCrossed(AuthoredEventDispatcher& events, const ResolvedLink& link, EntityId instigator);
