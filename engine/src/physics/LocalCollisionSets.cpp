#include <physics/LocalCollisionSets.h>

#include <core/logging/Logger.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/TriangleClip.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <algorithm>
#include <array>
#include <utility>

namespace
{
    // The interval a box covers along one axis of the aperture, from the origin.
    struct Interval
    {
        float Low = 0.0f;
        float High = 0.0f;
    };

    Interval Along(const Aabb3d& box, const Vec3d& origin, const Vec3d& axis)
    {
        const Vec3d centre = box.Center() - origin;
        const Vec3d half = box.HalfExtent();
        const float middle = centre.Dot(axis);
        const float radius =
            half.X * std::abs(axis.X) + half.Y * std::abs(axis.Y) + half.Z * std::abs(axis.Z);
        return Interval{ middle - radius, middle + radius };
    }

    bool Reaches(const ApertureFrame& frame, const Vec3d& centre, const Aabb3d& swept)
    {
        if (ApertureSignedDistance(frame, centre) < -ApertureTolerance::PlaneSide)
            return false;
        const Interval depth = Along(swept, frame.Origin, frame.Normal);
        const Interval across = Along(swept, frame.Origin, frame.Right);
        const Interval up = Along(swept, frame.Origin, frame.Up);
        return depth.Low <= 0.0f && across.Low <= frame.HalfExtents.X && across.High >= -frame.HalfExtents.X
            && up.Low <= frame.HalfExtents.Y && up.High >= -frame.HalfExtents.Y;
    }

    bool WithinReach(const ApertureFrame& frame, const Aabb3d& swept)
    {
        constexpr float margin = LocalCollisionSets::ReachMargin;
        const Interval depth = Along(swept, frame.Origin, frame.Normal);
        const Interval across = Along(swept, frame.Origin, frame.Right);
        const Interval up = Along(swept, frame.Origin, frame.Up);
        return depth.Low >= -margin && depth.High <= margin && across.Low >= -frame.HalfExtents.X - margin
            && across.High <= frame.HalfExtents.X + margin && up.Low >= -frame.HalfExtents.Y - margin
            && up.High <= frame.HalfExtents.Y + margin;
    }

    // The frame moved CollisionCut out in front of its plane.
    ApertureFrame CutFrame(const ApertureFrame& frame)
    {
        ApertureFrame cut = frame;
        cut.Origin = frame.Origin + frame.Normal * ApertureTolerance::CollisionCut;
        return cut;
    }
}

Aabb3d LocalCollisionReach(const ApertureFrame& frame)
{
    constexpr float margin = LocalCollisionSets::ReachMargin;
    const Vec3d right = frame.Right * (frame.HalfExtents.X + margin);
    const Vec3d up = frame.Up * (frame.HalfExtents.Y + margin);
    const Vec3d depth = frame.Normal * margin;
    Aabb3d reach = Aabb3d::Empty();
    for (const float x : { -1.0f, 1.0f })
        for (const float y : { -1.0f, 1.0f })
            for (const float z : { -1.0f, 1.0f })
                reach.ExpandToInclude(frame.Origin + right * x + up * y + depth * z);
    return reach;
}

std::vector<Vec3d> LocalCollisionTriangles(std::span<const Vec3d> nearTriangles, const ApertureFrame& near,
                                           std::span<const Vec3d> farTriangles, const ApertureFrame& far,
                                           const Transform3f& farToNear)
{
    std::vector<Vec3d> set =
        CutTrianglesBehindAperture(ClipTriangles(nearTriangles, LocalCollisionReach(near)), CutFrame(near));
    const ApertureFrame farCut = CutFrame(far);
    const std::vector<Vec3d> ahead = ClipTriangles(ClipTriangles(farTriangles, LocalCollisionReach(far)),
                                                   Plane::FromNormalAndPoint(farCut.Normal, farCut.Origin));
    set.reserve(set.size() + ahead.size());
    for (const Vec3d& corner : ahead)
        set.push_back(farToNear.TransformPoint(corner));
    return set;
}

LocalCollisionSets::LocalCollisionSets(PhysicsWorld& physics, CollisionShapeCache& shapes)
    : Physics(physics)
    , Shapes(shapes)
{
}

LocalCollisionSets::~LocalCollisionSets()
{
    Clear();
}

const LocalCollisionSets::Entry* LocalCollisionSets::FindEntry(LinkId link) const
{
    const auto at = std::ranges::lower_bound(Entries, link.Value, {}, IdOf);
    return at != Entries.end() && at->Link.Id == link ? &*at : nullptr;
}

LocalCollisionSets::Entry* LocalCollisionSets::FindEntry(LinkId link)
{
    return const_cast<Entry*>(std::as_const(*this).FindEntry(link));
}

void LocalCollisionSets::Request(const ResolvedLink& link)
{
    if (Entry* held = FindEntry(link.Id); held != nullptr)
    {
        if (held->Link.FrameA != link.FrameA || held->Link.FrameB != link.FrameB)
        {
            held->Link = link;
            held->Stale = true;
        }
        return;
    }
    Entries.insert(std::ranges::lower_bound(Entries, link.Id.Value, {}, IdOf),
                   Entry{ .Link = link, .A = Side{ .Frame = link.FrameA }, .B = Side{ .Frame = link.FrameB } });
}

void LocalCollisionSets::Release(Side& side)
{
    if (side.Body.IsValid())
        Physics.RemoveBody(side.Body);
    Shapes.Release(side.Shape);
    side.Body = PhysicsBodyId{};
    side.Shape = CollisionShapeHandle{};
}

void LocalCollisionSets::Release(Entry& entry)
{
    Release(entry.A);
    Release(entry.B);
    if (entry.Status == State::Built)
        Stats_.Alive -= 2;
}

void LocalCollisionSets::Remove(LinkId link)
{
    Entry* entry = FindEntry(link);
    if (entry == nullptr)
        return;
    if (entry->Status == State::Built)
        ++Stats_.LinksRemoved;
    Release(*entry);
    Entries.erase(Entries.begin() + (entry - Entries.data()));
}

void LocalCollisionSets::Clear()
{
    while (!Entries.empty())
        Remove(Entries.back().Link.Id);
}

void LocalCollisionSets::MarkStale()
{
    for (Entry& entry : Entries)
        entry.Stale = true;
}

// A set already built stays in use until its replacement is made, so nothing
// sweeping between a change and the rebuild loses its static collision.
void LocalCollisionSets::Build(Entry& entry)
{
    const ResolvedLink& link = entry.Link;
    entry.Stale = false;
    std::vector<Vec3d> aroundA;
    std::vector<Vec3d> aroundB;
    Physics.CollectStaticTriangles(LocalCollisionReach(link.FrameA), aroundA);
    Physics.CollectStaticTriangles(LocalCollisionReach(link.FrameB), aroundB);
    const std::array<std::vector<Vec3d>, 2> triangles{
        LocalCollisionTriangles(aroundA, link.FrameA, aroundB, link.FrameB, link.BToA),
        LocalCollisionTriangles(aroundB, link.FrameB, aroundA, link.FrameA, link.AToB),
    };
    const std::size_t largest = std::max(triangles[0].size(), triangles[1].size()) / 3;
    Outcomes.push_back(BuildOutcome{ .Link = link.Id, .Triangles = largest });

    std::array<Side, 2> made{ Side{ .Frame = link.FrameA }, Side{ .Frame = link.FrameB } };
    bool failed = largest > MaxTriangles;
    if (failed)
        ++Stats_.OverTriangleCap;
    for (std::size_t index = 0; index < made.size() && !failed; ++index)
    {
        if (triangles[index].empty())
            continue;
        made[index].Shape = Shapes.BuildMesh(triangles[index]);
        BodyDesc desc;
        desc.MeshShape = made[index].Shape;
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::LocalCollision;
        desc.UserData = PackEntity(EntityId{});
        made[index].Body = made[index].Shape.IsValid() ? Physics.AddBody(desc) : PhysicsBodyId{};
        if (!made[index].Body.IsValid())
        {
            ++Stats_.BuildFailures;
            failed = true;
        }
    }

    Release(entry);
    if (failed)
    {
        Release(made[0]);
        Release(made[1]);
        entry.Status = State::Refused;
        ReportRefused(Outcomes.back());
        return;
    }
    entry.A = made[0];
    entry.B = made[1];
    entry.Status = State::Built;
    Stats_.Alive += 2;
    ++Stats_.LinksBuilt;
    Stats_.LargestTriangles = std::max(Stats_.LargestTriangles, static_cast<std::uint32_t>(largest));
    Outcomes.back().Built = true;
}

void LocalCollisionSets::ReportRefused(const BuildOutcome& outcome)
{
    if (std::ranges::find(Reported, outcome.Link) != Reported.end())
        return;
    Reported.push_back(outcome.Link);
    if (Log == nullptr)
        return;
    if (outcome.Triangles > MaxTriangles)
        Log->Error("link {}: {} static triangles around an aperture, more than the {} a local collision set holds; "
                   "the link is a solid wall and refuses crossings",
                   LinkIdToString(outcome.Link), outcome.Triangles, MaxTriangles);
    else
        Log->Error("link {}: its local collision sets could not be made; the link is a solid wall and refuses "
                   "crossings",
                   LinkIdToString(outcome.Link));
}

std::span<const LocalCollisionSets::BuildOutcome> LocalCollisionSets::BuildPending()
{
    Outcomes.clear();
    for (Entry& entry : Entries)
        if (entry.Status == State::Pending || entry.Stale)
            Build(entry);
    return Outcomes;
}

bool LocalCollisionSets::Holds(LinkId link) const
{
    return FindEntry(link) != nullptr;
}

std::optional<StaticCollisionSource> LocalCollisionSets::Find(LocalCollisionKey key) const
{
    const Entry* entry = FindEntry(key.Link);
    if (entry == nullptr || entry->Status != State::Built)
        return std::nullopt;
    const Side& side = key.Side == DockSide::A ? entry->A : entry->B;
    return StaticCollisionSource{ .UsesLocalSet = true, .LocalSet = side.Body };
}

std::size_t LocalCollisionSets::BuiltLinks() const
{
    return static_cast<std::size_t>(Stats_.Alive / 2);
}

StaticCollisionSource LocalCollisionSets::Choose(std::optional<LocalCollisionKey> held,
                                                 const LocalCollisionMotion& motion)
{
    const auto use = [&](const Entry& entry, DockSide side) {
        const Side& at = side == DockSide::A ? entry.A : entry.B;
        if (WithinReach(at.Frame, motion.Probed))
            return StaticCollisionSource{ .UsesLocalSet = true, .LocalSet = at.Body };
        ++Stats_.BeyondReach;
        return StaticCollisionSource{};
    };
    if (held)
    {
        const Entry* entry = FindEntry(held->Link);
        return entry != nullptr && entry->Status == State::Built ? use(*entry, held->Side) : StaticCollisionSource{};
    }
    for (const Entry& entry : Entries)
    {
        if (entry.Status != State::Built)
            continue;
        if (Reaches(entry.A.Frame, motion.Centre, motion.Swept))
            return use(entry, DockSide::A);
        if (Reaches(entry.B.Frame, motion.Centre, motion.Swept))
            return use(entry, DockSide::B);
    }
    return {};
}
