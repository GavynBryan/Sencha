#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <math/geometry/3d/Transform3d.h>
#include <physics/CharacterReach.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsTypes.h>
#include <physics/PhysicsWorld.h>
#include <zone/WorldPartitionIds.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

class CollisionShapeCache;
class Logger;
struct ResolvedLink;

// One aperture of a link.
struct LocalCollisionKey
{
    LinkId Link{};
    DockSide Side = DockSide::A;

    friend bool operator==(const LocalCollisionKey&, const LocalCollisionKey&) = default;
};

// Something about to move, as the choice of its static collision sees it.
struct LocalCollisionMotion
{
    Vec3d Centre = Vec3d::Zero();
    // Its shape's bounds over the step.
    Aabb3d Swept = Aabb3d::Empty();
    // Swept, grown by everything the move reads past its shape.
    Aabb3d Probed = Aabb3d::Empty();
    // Unit vector its floors face.
    Vec3d Up = Vec3d::Up();
};

// What a choice of static collision settled on.
struct LocalCollisionChoice
{
    StaticCollisionSource Source{};
    // The aperture it is at; none when it meets the level's away from any.
    std::optional<LocalCollisionKey> At{};
    // What it probes is past the reach of the sets at `At`, so it met the level's.
    bool BeyondReach = false;
    // That aperture's frame when it lies in a floor, until the sets next change.
    const ApertureFrame* FloorOpening = nullptr;
};

// Whether the aperture is closed to whoever is choosing, which then passes over it.
using ApertureClosed = std::function<bool(LocalCollisionKey, const ApertureFrame&)>;

struct LocalCollisionStats
{
    // Sets alive now, two for each link whose sets are built.
    std::uint32_t Alive = 0;
    std::uint32_t LargestTriangles = 0;
    // Links built or refused, one per link each time its sets are made again.
    std::uint64_t Builds = 0;
    std::uint64_t LinksBuilt = 0;
    std::uint64_t LinksRemoved = 0;
    // Builds refused because a set held more than MaxTriangles.
    std::uint64_t OverTriangleCap = 0;
    // Builds whose mesh or body could not be made, the physics world's MaxBodies spent among them.
    std::uint64_t BuildFailures = 0;
    // Builds that found a surface across an aperture's centre just in front of its plane.
    std::uint64_t EmbeddedApertures = 0;
    // Choices that found something larger than a set's reach at its aperture,
    // which met the level's static geometry instead.
    std::uint64_t BeyondReach = 0;
    // Links asked to reach past MaxAskedReach, once for each.
    std::uint64_t ReachPastMaximum = 0;
    // Builds at ReachMargin because the reach asked for held more than MaxTriangles.
    std::uint64_t ReachGivenUp = 0;
    // Gathers of a link's static triangles at a reach asked for, whether or not it was kept.
    std::uint64_t AskedGathers = 0;
};

// Per aperture of each active link, one static body holding the static geometry
// around it with the opening cut through and the far side carried in behind it
// (docs/physics/local-collision.md).
class LocalCollisionSets
{
public:
    // Triangles one set may hold. Past it neither of the link's sets is built.
    static constexpr std::size_t MaxTriangles = 4096;
    // Metres every set reaches past its aperture's rectangle, in front of its plane and
    // behind it: what the default character reads, with one 60 Hz tick at its speed limit.
    static constexpr float ReachMargin =
        CharacterApertureReach(CharacterController{}, kDefaultCharacterSpeedLimit / 60.0f);
    // The most a mover may ask a link to reach, in metres.
    static constexpr float MaxAskedReach = 8.0f;
    // The bounding radius a shape a linked query sweeps must stay under to meet the
    // sets: inside the reach it fits, and short of it it cannot touch the opening.
    static constexpr float QueryShapeReach = (ReachMargin - ApertureTolerance::CollisionCut) * 0.5f;

    // Starts the world tracking static changes, which BuildPending reads.
    LocalCollisionSets(PhysicsWorld& physics, CollisionShapeCache& shapes);
    ~LocalCollisionSets();
    LocalCollisionSets(const LocalCollisionSets&) = delete;
    LocalCollisionSets& operator=(const LocalCollisionSets&) = delete;

    // Where a link whose sets cannot be built is reported, once per link.
    void SetLog(Logger* log) { Log = log; }

    // Holds the sets of the links in `active`, in link id order, whose zones are both in
    // Physics, and removes every other link's. Work is proportional to the links held and given.
    void Reconcile(std::span<const ResolvedLink> active);
    // Both of the link's sets are built at the next BuildPending, from the
    // static bodies standing then; a link already held is built again only if its frames moved.
    void Request(const ResolvedLink& link);
    void Remove(LinkId link);
    void Clear();
    // Static collision changed inside `changed`: each link whose reach meets it is built
    // again at the next BuildPending. BuildPending also takes the world's own record of
    // static bodies made or removed.
    void MarkStale(const Aabb3d& changed);

    struct BuildOutcome
    {
        LinkId Link{};
        bool Built = false;
        std::size_t Triangles = 0;
    };
    // The link's sets reach at least `metres` from the next build on, while the link is held:
    // for a mover ReachMargin is too short for. Past MaxAskedReach the ask is refused; past
    // MaxTriangles it is given up for ReachMargin until static collision changes in its reach.
    void AskReach(LinkId link, float metres);
    // Builds what was requested or marked stale; a stale link's old sets stay in use until
    // then, and are released just before its new ones are made. Owner thread, after the
    // static bodies are synced and before anything sweeps.
    std::span<const BuildOutcome> BuildPending();
    // Builds one held link's sets now if they are requested or stale, for a caller that knows
    // the static bodies around both apertures are standing. Owner thread.
    void BuildIfPending(LinkId link);

    // Whether the link was requested and not removed, built or not.
    [[nodiscard]] bool Holds(LinkId link) const;
    [[nodiscard]] bool HoldsAny() const { return !Entries.empty(); }
    // The set at one aperture; none while its link's sets are not built.
    [[nodiscard]] std::optional<StaticCollisionSource> Find(LocalCollisionKey key) const;
    [[nodiscard]] std::size_t BuiltLinks() const;

    // The set at the aperture a crossing holds it at, else at the first in link order it reaches
    // from in front, passing over any that `closed` names; else the level's
    // (docs/physics/local-collision.md).
    [[nodiscard]] LocalCollisionChoice Choose(std::optional<LocalCollisionKey> held,
                                              const LocalCollisionMotion& motion,
                                              const ApertureClosed& closed = {}) const;
    // Counts a choice that was beyond reach; the caller's, so a choice stays read-only.
    void CountBeyondReach() { ++Stats_.BeyondReach; }

    [[nodiscard]] const LocalCollisionStats& Stats() const { return Stats_; }

private:
    struct Side
    {
        ApertureFrame Frame{};
        Aabb3d Reach = Aabb3d::Empty();
        PhysicsBodyId Body{};
        CollisionShapeHandle Shape{};
    };

    enum class State : std::uint8_t
    {
        Pending,
        Built,
        Refused,
    };

    struct Entry
    {
        LinkId Id{};
        Transform3f AToB{};
        Transform3f BToA{};
        State Status = State::Pending;
        // Built from static collision that has changed since.
        bool Stale = false;
        // Given since the last Reconcile finished.
        bool Wanted = false;
        // What the sets reach, and the most asked of them.
        float Reach = ReachMargin;
        float AskedReach = ReachMargin;
        // AskedReach held more than MaxTriangles and nothing in its reach has changed since.
        bool AskedReachGivenUp = false;
        // An ask past MaxAskedReach was refused.
        bool AskedPastMaximum = false;
        Side A{};
        Side B{};
    };

    enum class Report : std::uint8_t
    {
        Refused,
        Embedded,
        ReachGivenUp,
        ReachPastMaximum,
    };

    struct Reported
    {
        LinkId Link{};
        Report Kind = Report::Refused;

        friend bool operator==(const Reported&, const Reported&) = default;
    };

    static std::uint64_t IdOf(const Entry& entry) { return entry.Id.Value; }
    static const Side& SideOf(const Entry& entry, DockSide side) { return side == DockSide::A ? entry.A : entry.B; }
    Entry* FindEntry(LinkId link);
    [[nodiscard]] const Entry* FindEntry(LinkId link) const;
    void Build(Entry& entry);
    using SideTriangles = std::array<SourcedTriangles, 2>;
    static void SetReach(Entry& entry, float reach);
    // What both sets would hold if the entry reached `reach`.
    [[nodiscard]] SideTriangles Gather(const Entry& entry, float reach) const;
    // Settles what the entry reaches, the reach asked for or ReachMargin when that holds too many, and gathers it.
    [[nodiscard]] SideTriangles SettleReach(Entry& entry);
    [[nodiscard]] bool MakeSet(Side& side, const SourcedTriangles& triangles);
    void Release(Side& side);
    void Release(Entry& entry);
    void TrackStaticChangesWhileHeld();

    // Whether `what` of the link was already logged, which it is from then on until the link is removed.
    bool FirstReport(LinkId link, Report what);
    void ReportRefused(const BuildOutcome& outcome);
    void ReportEmbedded(LinkId link, DockSide side);
    void ReportReachGivenUp(const Entry& entry, std::size_t triangles);
    void ReportReachPastMaximum(const Entry& entry, float metres);

    PhysicsWorld& Physics;
    CollisionShapeCache& Shapes;
    Logger* Log = nullptr;
    std::vector<Reported> Logged;
    // In link id order, so a choice between two apertures is the same on every machine.
    std::vector<Entry> Entries;
    std::vector<BuildOutcome> Outcomes;
    LocalCollisionStats Stats_;
};

// The world box whose static triangles a set at `frame` reads.
[[nodiscard]] Aabb3d LocalCollisionReach(const ApertureFrame& frame, float margin = LocalCollisionSets::ReachMargin);

// The triangles of the set at `near`: `nearTriangles` with the prism cut out,
// joined to `farTriangles` in front of `far`, turned by `farToNear`. Each list is
// offsets from its own aperture's origin, and so is the set, so its pieces meet as
// well far from the world's origin as at it. Each piece keeps its triangle's source,
// marked carried when it came from `far`. Pure.
[[nodiscard]] SourcedTriangles LocalCollisionTriangles(const SourcedTriangles& nearTriangles, const ApertureFrame& near,
                                                       const SourcedTriangles& farTriangles, const ApertureFrame& far,
                                                       const Quatf& farToNear,
                                                       float margin = LocalCollisionSets::ReachMargin);

// Whether `triangles` put a surface across the aperture's centre in front of its plane
// by more than ApertureTolerance::CollisionCut and no more than EmbeddedDepth: the face
// of a wall the aperture is set into, left standing across the opening. Pure.
[[nodiscard]] bool ApertureEmbeddedInSurface(std::span<const Vec3d> triangles, const ApertureFrame& frame);
