#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <physics/CollisionShape.h>
#include <physics/PhysicsTypes.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionIds.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class CollisionShapeCache;
class Logger;
class PhysicsWorld;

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
};

struct LocalCollisionStats
{
    // Sets alive now, two for each link whose sets are built.
    std::uint32_t Alive = 0;
    std::uint32_t LargestTriangles = 0;
    std::uint64_t LinksBuilt = 0;
    std::uint64_t LinksRemoved = 0;
    // Builds refused because a set held more than MaxTriangles.
    std::uint64_t OverTriangleCap = 0;
    // Builds whose mesh or body could not be made.
    std::uint64_t BuildFailures = 0;
    // Choices that found something larger than a set's reach at its aperture,
    // which met the level's static geometry instead.
    std::uint64_t BeyondReach = 0;
};

// Per aperture of each active link, one static body holding the static geometry
// around it with the opening cut through and the far side carried in behind it
// (docs/physics/local-collision.md).
class LocalCollisionSets
{
public:
    // Triangles one set may hold. Past it neither of the link's sets is built.
    static constexpr std::size_t MaxTriangles = 4096;
    // Metres the reach extends past the aperture's rectangle, in front of its
    // plane and behind it: the largest shape that may use a set, with one tick of travel.
    static constexpr float ReachMargin = 2.5f;

    LocalCollisionSets(PhysicsWorld& physics, CollisionShapeCache& shapes);
    ~LocalCollisionSets();
    LocalCollisionSets(const LocalCollisionSets&) = delete;
    LocalCollisionSets& operator=(const LocalCollisionSets&) = delete;

    // Where a link whose sets cannot be built is reported, once per link.
    void SetLog(Logger* log) { Log = log; }

    // Both of the link's sets are built at the next BuildPending, from the
    // static bodies standing then; a link already held is built again only if its frames moved.
    void Request(const ResolvedLink& link);
    void Remove(LinkId link);
    void Clear();
    // Static collision changed: every held link is built again at the next BuildPending.
    void MarkStale();

    struct BuildOutcome
    {
        LinkId Link{};
        bool Built = false;
        std::size_t Triangles = 0;
    };
    // Builds what was requested or marked stale. Owner thread, after the
    // static bodies are synced and before anything sweeps.
    std::span<const BuildOutcome> BuildPending();

    // Whether the link was requested and not removed, built or not.
    [[nodiscard]] bool Holds(LinkId link) const;
    // The set at one aperture; none while its link's sets are not built.
    [[nodiscard]] std::optional<StaticCollisionSource> Find(LocalCollisionKey key) const;
    [[nodiscard]] std::size_t BuiltLinks() const;

    // The set of the aperture a crossing holds it at, else of the first aperture in link
    // order whose prism its swept shape reaches from in front; the level's when none
    // is reached or what it probes is past the reach (docs/physics/local-collision.md).
    [[nodiscard]] StaticCollisionSource Choose(std::optional<LocalCollisionKey> held,
                                               const LocalCollisionMotion& motion);

    [[nodiscard]] const LocalCollisionStats& Stats() const { return Stats_; }

private:
    struct Side
    {
        ApertureFrame Frame{};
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
        ResolvedLink Link{};
        State Status = State::Pending;
        // Built from static collision that has changed since.
        bool Stale = false;
        Side A{};
        Side B{};
    };

    static std::uint64_t IdOf(const Entry& entry) { return entry.Link.Id.Value; }
    Entry* FindEntry(LinkId link);
    [[nodiscard]] const Entry* FindEntry(LinkId link) const;
    void Build(Entry& entry);
    void Release(Side& side);
    void Release(Entry& entry);

    void ReportRefused(const BuildOutcome& outcome);

    PhysicsWorld& Physics;
    CollisionShapeCache& Shapes;
    Logger* Log = nullptr;
    std::vector<LinkId> Reported;
    // In link id order, so a choice between two apertures is the same on every machine.
    std::vector<Entry> Entries;
    std::vector<BuildOutcome> Outcomes;
    LocalCollisionStats Stats_;
};

// The world box whose static triangles a set at `frame` reads.
[[nodiscard]] Aabb3d LocalCollisionReach(const ApertureFrame& frame);

// The triangles of the set at `near`: `nearTriangles` with the prism cut out,
// joined to `farTriangles` in front of `far`, carried by `farToNear`. Pure.
[[nodiscard]] std::vector<Vec3d> LocalCollisionTriangles(std::span<const Vec3d> nearTriangles,
                                                         const ApertureFrame& near,
                                                         std::span<const Vec3d> farTriangles,
                                                         const ApertureFrame& far, const Transform3f& farToNear);
