#include <physics/LocalCollisionSets.h>

#include "SeamCorners.h"

#include <core/logging/Logger.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/TriangleClip.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace
{
    // The two ends of where a triangle that stands out in front of the plane meets it, in the
    // aperture's own coordinates; none for one along the plane or short of it.
    std::optional<std::pair<Vec2d, Vec2d>> WhereItMeetsThePlane(std::span<const Vec3d> triangle,
                                                                const ApertureFrame& near, float onPlaneWithin)
    {
        const std::vector<Vec3d> front =
            ClipConvexPolygon(triangle, Plane::FromNormalAndPoint(near.Normal, near.Origin));
        std::vector<Vec2d> onPlane;
        float out = 0.0f;
        for (const Vec3d& corner : front)
        {
            const float distance = ApertureSignedDistance(near, corner);
            out = std::max(out, distance);
            if (distance <= onPlaneWithin)
                onPlane.push_back(ApertureCoordinates(near, corner));
        }
        if (out <= ApertureTolerance::CollisionCut || onPlane.size() < 2)
            return std::nullopt;
        return std::pair{ onPlane.front(), onPlane.back() };
    }

    // How far a wall is cut back from a surface that runs into the opening along one of its sides, as a floor
    // does over its sill. The backend holds a body back from an edge up to 2 cm ahead of it.
    constexpr float kClearOfWallEdge = 0.03f;

    // Corners are merged as far apart as it takes for what rounding leaves between two kept apart to tilt
    // the floor between them by less than the 5 degrees at which the backend takes an edge for a corner.
    constexpr float kMergedPerRounding = 12.0f;

    // Whether a surface that meets the plane from `ends.first` to `ends.second` runs into the rectangle along
    // the side of it at `side` (1 or -1) on `axis`, to `within` metres.
    bool RunsInAlong(const std::pair<Vec2d, Vec2d>& ends, const Vec2d& half, int axis, float side, float within)
    {
        const auto isBeside = [&](const Vec2d& end) {
            const float past = side * end[axis] - half[axis];
            return past <= within && past > -kClearOfWallEdge;
        };
        const auto [least, most] = std::minmax(ends.first[1 - axis], ends.second[1 - axis]);
        const float across = half[1 - axis] - within;
        return isBeside(ends.first) && isBeside(ends.second) && least < across && most > -across;
    }

    // The opening to cut in the wall `near` is set on: its rectangle, grown on each side that a surface
    // in `triangles` runs in along.
    ApertureFrame WallOpening(std::span<const Vec3d> triangles, const ApertureFrame& near, float within)
    {
        Vec2d grownAhead = Vec2d::Zero();
        Vec2d grownBehind = Vec2d::Zero();
        for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
        {
            const std::optional<std::pair<Vec2d, Vec2d>> met =
                WhereItMeetsThePlane(triangles.subspan(first, 3), near, within);
            for (int axis = 0; met.has_value() && axis < 2; ++axis)
            {
                if (RunsInAlong(*met, near.HalfExtents, axis, 1.0f, within))
                    grownAhead[axis] = kClearOfWallEdge;
                if (RunsInAlong(*met, near.HalfExtents, axis, -1.0f, within))
                    grownBehind[axis] = kClearOfWallEdge;
            }
        }
        ApertureFrame opening = near;
        opening.Origin += near.Right * ((grownAhead.X - grownBehind.X) * 0.5f)
            + near.Up * ((grownAhead.Y - grownBehind.Y) * 0.5f);
        opening.HalfExtents = near.HalfExtents + (grownAhead + grownBehind) * 0.5f;
        return opening;
    }

    // The same frame in offsets from its own origin, as the triangles of a set are held.
    ApertureFrame AboutItsOrigin(ApertureFrame frame)
    {
        frame.Origin = Vec3d::Zero();
        return frame;
    }

    std::size_t LargestOf(const std::array<SourcedTriangles, 2>& triangles)
    {
        return std::max(triangles[0].Sources.size(), triangles[1].Sources.size());
    }

    bool HoldsSets(const ResolvedLink& link)
    {
        return link.ParticipationA.Physics && link.ParticipationB.Physics;
    }

    template <typename Cut, typename Place>
    void AppendCutRuns(const SourcedTriangles& from, const Cut& cut, bool carried, const Place& place,
                       SourcedTriangles& into)
    {
        const std::span<const Vec3d> corners(from.Corners);
        const std::size_t count = std::min(from.Sources.size(), corners.size() / 3);
        for (std::size_t first = 0; first < count;)
        {
            std::size_t end = first + 1;
            while (end < count && from.Sources[end] == from.Sources[first])
                ++end;
            const std::vector<Vec3d> kept = cut(corners.subspan(first * 3, (end - first) * 3));
            for (const Vec3d& corner : kept)
                into.Corners.push_back(place(corner));
            into.Sources.insert(into.Sources.end(), kept.size() / 3,
                                TriangleSource{ .Entity = from.Sources[first].Entity, .Carried = carried });
            first = end;
        }
    }
}

bool ApertureEmbeddedInSurface(std::span<const Vec3d> triangles, const ApertureFrame& frame)
{
    for (std::size_t first = 0; first + 2 < triangles.size(); first += 3)
    {
        const std::array<Vec2d, 3> across{ ApertureCoordinates(frame, triangles[first]),
                                           ApertureCoordinates(frame, triangles[first + 1]),
                                           ApertureCoordinates(frame, triangles[first + 2]) };
        const auto edge = [&](std::size_t from, std::size_t to) {
            return across[from].X * across[to].Y - across[from].Y * across[to].X;
        };
        const float area = edge(0, 1) + edge(1, 2) + edge(2, 0);
        if (std::abs(area) < 1.0e-9f)
            continue;
        // Barycentric weights of the centre in the triangle's shadow on the plane.
        const std::array<float, 3> weight{ edge(1, 2) / area, edge(2, 0) / area, edge(0, 1) / area };
        if (weight[0] < 0.0f || weight[1] < 0.0f || weight[2] < 0.0f)
            continue;
        float depth = 0.0f;
        for (std::size_t corner = 0; corner < 3; ++corner)
            depth += weight[corner] * ApertureSignedDistance(frame, triangles[first + corner]);
        if (depth > ApertureTolerance::CollisionCut && depth <= ApertureTolerance::EmbeddedDepth)
            return true;
    }
    return false;
}

Aabb3d LocalCollisionReach(const ApertureFrame& frame, float margin)
{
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

SourcedTriangles LocalCollisionTriangles(const SourcedTriangles& nearTriangles, const ApertureFrame& near,
                                         const SourcedTriangles& farTriangles, const ApertureFrame& far,
                                         const Quatf& farToNear, float margin)
{
    SourcedTriangles set;
    // The level's corners were stored where it stands, so how well they lie on a plane is read there.
    const float onPlane = std::max(ApertureStandOff(near), ApertureStandOff(far));
    // What was placed the whole cut in front of an aperture stands there and is no part of its wall.
    const float flush = std::max(ApertureTolerance::CollisionCut - onPlane, onPlane);
    const ApertureFrame nearAtZero = AboutItsOrigin(near);
    const Aabb3d nearReach = LocalCollisionReach(nearAtZero, margin);
    const ApertureCut cut{ .Opening = nearAtZero,
                           .WallOpening = WallOpening(nearTriangles.Corners, nearAtZero, onPlane),
                           .Flush = flush,
                           .OnASide = onPlane };
    AppendCutRuns(
        nearTriangles,
        [&](std::span<const Vec3d> run) { return CutTrianglesAtAperture(ClipTriangles(run, nearReach), cut); }, false,
        [](const Vec3d& corner) { return corner; }, set);
    const ApertureFrame farAtZero = AboutItsOrigin(far);
    const Aabb3d farReach = LocalCollisionReach(farAtZero, margin);
    const Plane ahead = Plane::FromNormalAndPoint(farAtZero.Normal, farAtZero.Origin);
    AppendCutRuns(
        farTriangles,
        [&](std::span<const Vec3d> run) { return ClipTrianglesClearOf(ClipTriangles(run, farReach), ahead, flush); },
        true, [&](const Vec3d& corner) { return farToNear.RotateVector(corner); }, set);
    ShareCornersOnPlane(set, Plane::FromNormalAndPoint(nearAtZero.Normal, nearAtZero.Origin), onPlane,
                        onPlane * kMergedPerRounding);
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
    return at != Entries.end() && at->Id == link ? &*at : nullptr;
}

LocalCollisionSets::Entry* LocalCollisionSets::FindEntry(LinkId link)
{
    return const_cast<Entry*>(std::as_const(*this).FindEntry(link));
}

void LocalCollisionSets::Request(const ResolvedLink& link)
{
    Entry* held = FindEntry(link.Id);
    if (held == nullptr)
    {
        held = &*Entries.insert(std::ranges::lower_bound(Entries, link.Id.Value, {}, IdOf), Entry{ .Id = link.Id });
        TrackStaticChangesWhileHeld();
    }
    else if (held->A.Frame != link.FrameA || held->B.Frame != link.FrameB)
    {
        held->Stale = true;
        held->AskedReachGivenUp = false;
    }
    held->Wanted = true;
    held->AToB = link.AToB;
    held->BToA = link.BToA;
    held->A.Frame = link.FrameA;
    held->B.Frame = link.FrameB;
    SetReach(*held, held->Reach);
}

void LocalCollisionSets::Reconcile(std::span<const ResolvedLink> active)
{
    for (const ResolvedLink& link : active)
        if (HoldsSets(link))
            Request(link);
    std::erase_if(Entries, [this](Entry& entry) {
        if (entry.Wanted)
        {
            entry.Wanted = false;
            return false;
        }
        if (entry.Status == State::Built)
            ++Stats_.LinksRemoved;
        Release(entry);
        std::erase_if(Logged, [&](const Reported& logged) { return logged.Link == entry.Id; });
        return true;
    });
    TrackStaticChangesWhileHeld();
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
    entry.Status = State::Pending;
}

void LocalCollisionSets::Remove(LinkId link)
{
    Entry* entry = FindEntry(link);
    if (entry == nullptr)
        return;
    if (entry->Status == State::Built)
        ++Stats_.LinksRemoved;
    Release(*entry);
    std::erase_if(Logged, [&](const Reported& logged) { return logged.Link == link; });
    Entries.erase(Entries.begin() + (entry - Entries.data()));
    TrackStaticChangesWhileHeld();
}

// A set reads the level when it is built, so only changes made while one is held matter.
void LocalCollisionSets::TrackStaticChangesWhileHeld()
{
    Physics.TrackStaticChanges(!Entries.empty());
}

void LocalCollisionSets::Clear()
{
    while (!Entries.empty())
        Remove(Entries.back().Id);
}

void LocalCollisionSets::MarkStale(const Aabb3d& changed)
{
    for (Entry& entry : Entries)
    {
        if (entry.AskedReachGivenUp
            && (LocalCollisionReach(entry.A.Frame, entry.AskedReach).Intersects(changed)
                || LocalCollisionReach(entry.B.Frame, entry.AskedReach).Intersects(changed)))
        {
            entry.AskedReachGivenUp = false;
            entry.Stale = true;
        }
        else if (entry.A.Reach.Intersects(changed) || entry.B.Reach.Intersects(changed))
            entry.Stale = true;
    }
}

void LocalCollisionSets::AskReach(LinkId link, float metres)
{
    Entry* entry = FindEntry(link);
    if (entry == nullptr || !std::isfinite(metres) || metres <= entry->AskedReach)
        return;
    if (metres > MaxAskedReach)
    {
        if (!std::exchange(entry->AskedPastMaximum, true))
        {
            ++Stats_.ReachPastMaximum;
            ReportReachPastMaximum(*entry, metres);
        }
        return;
    }
    if (entry->AskedReachGivenUp)
        return;
    entry->AskedReach = metres;
    entry->Stale = true;
}

void LocalCollisionSets::SetReach(Entry& entry, float reach)
{
    entry.Reach = reach;
    entry.A.Reach = LocalCollisionReach(entry.A.Frame, reach);
    entry.B.Reach = LocalCollisionReach(entry.B.Frame, reach);
}

LocalCollisionSets::SideTriangles LocalCollisionSets::Gather(const Entry& entry, float reach) const
{
    SourcedTriangles aroundA;
    SourcedTriangles aroundB;
    Physics.CollectStaticTriangles(LocalCollisionReach(entry.A.Frame, reach), entry.A.Frame.Origin, aroundA);
    Physics.CollectStaticTriangles(LocalCollisionReach(entry.B.Frame, reach), entry.B.Frame.Origin, aroundB);
    return { LocalCollisionTriangles(aroundA, entry.A.Frame, aroundB, entry.B.Frame, entry.BToA.Rotation, reach),
             LocalCollisionTriangles(aroundB, entry.B.Frame, aroundA, entry.A.Frame, entry.AToB.Rotation, reach) };
}

LocalCollisionSets::SideTriangles LocalCollisionSets::SettleReach(Entry& entry)
{
    if (entry.AskedReach > ReachMargin && !entry.AskedReachGivenUp)
    {
        ++Stats_.AskedGathers;
        SideTriangles asked = Gather(entry, entry.AskedReach);
        const std::size_t largest = LargestOf(asked);
        if (largest <= MaxTriangles)
        {
            SetReach(entry, entry.AskedReach);
            return asked;
        }
        entry.AskedReachGivenUp = true;
        ReportReachGivenUp(entry, largest);
    }
    if (entry.AskedReachGivenUp)
        ++Stats_.ReachGivenUp;
    SetReach(entry, ReachMargin);
    return Gather(entry, ReachMargin);
}

bool LocalCollisionSets::MakeSet(Side& side, const SourcedTriangles& triangles)
{
    const CollisionShapeCache::MeshBuild mesh = Shapes.BuildMesh(triangles.Corners);
    if (mesh.Status == CollisionShapeCache::MeshBuildStatus::NoTriangles)
        return true;
    side.Shape = mesh.Shape;
    BodyDesc desc;
    desc.Position = side.Frame.Origin;
    desc.MeshShape = side.Shape;
    desc.Motion = BodyMotion::Static;
    desc.Layer = CollisionLayer::LocalCollision;
    desc.UserData = PackEntity(EntityId{});
    desc.TriangleSources = triangles.Sources;
    desc.Opening = Plane::FromNormalAndPoint(side.Frame.Normal, side.Frame.Origin);
    side.Body = side.Shape.IsValid() ? Physics.AddBody(desc) : PhysicsBodyId{};
    return side.Body.IsValid();
}

// Between the mark and this build the old sets stay in use. They are released
// here, before the new ones are made, so a link never needs more of the world's bodies
// than its two, and a rebuild at a full pool cannot be refused for its own old sets.
void LocalCollisionSets::Build(Entry& entry)
{
    entry.Stale = false;
    ++Stats_.Builds;
    const SideTriangles triangles = SettleReach(entry);
    const std::size_t largest = LargestOf(triangles);
    Outcomes.push_back(BuildOutcome{ .Link = entry.Id, .Triangles = largest });

    bool failed = largest > MaxTriangles;
    if (failed)
        ++Stats_.OverTriangleCap;
    for (std::size_t index = 0; index < triangles.size() && !failed; ++index)
        if (const DockSide side = index == 0 ? DockSide::A : DockSide::B;
            ApertureEmbeddedInSurface(triangles[index].Corners, AboutItsOrigin((index == 0 ? entry.A : entry.B).Frame)))
        {
            ++Stats_.EmbeddedApertures;
            ReportEmbedded(entry.Id, side);
        }

    Release(entry);
    for (std::size_t index = 0; index < triangles.size() && !failed; ++index)
        if (!MakeSet(index == 0 ? entry.A : entry.B, triangles[index]))
        {
            ++Stats_.BuildFailures;
            failed = true;
        }

    if (failed)
    {
        Release(entry.A);
        Release(entry.B);
        entry.Status = State::Refused;
        ReportRefused(Outcomes.back());
        return;
    }
    entry.Status = State::Built;
    Stats_.Alive += 2;
    ++Stats_.LinksBuilt;
    Stats_.LargestTriangles = std::max(Stats_.LargestTriangles, static_cast<std::uint32_t>(largest));
    Outcomes.back().Built = true;
}

bool LocalCollisionSets::FirstReport(LinkId link, Report what)
{
    const Reported key{ link, what };
    if (std::ranges::find(Logged, key) != Logged.end())
        return false;
    Logged.push_back(key);
    return Log != nullptr;
}

void LocalCollisionSets::ReportRefused(const BuildOutcome& outcome)
{
    if (!FirstReport(outcome.Link, Report::Refused))
        return;
    if (outcome.Triangles > MaxTriangles)
        Log->Error("link {}: {} static triangles around an aperture, more than the {} a local collision set holds; "
                   "the link is a solid wall and refuses crossings",
                   LinkIdToString(outcome.Link), outcome.Triangles, MaxTriangles);
    else
        Log->Error("link {}: its local collision sets could not be made (the physics world may be out of bodies, "
                   "PhysicsWorldConfig::MaxBodies); the link is a solid wall and refuses crossings",
                   LinkIdToString(outcome.Link));
}

void LocalCollisionSets::ReportEmbedded(LinkId link, DockSide side)
{
    if (!FirstReport(link, Report::Embedded))
        return;
    Log->Warn("link {}: aperture {} stands in front of the face of the wall it is set into by more than {} m, which "
              "leaves a sheet across the opening; move it back onto the wall's face",
              LinkIdToString(link), side == DockSide::A ? "A" : "B", ApertureTolerance::CollisionCut);
}

void LocalCollisionSets::ReportReachGivenUp(const Entry& entry, std::size_t triangles)
{
    if (!FirstReport(entry.Id, Report::ReachGivenUp))
        return;
    Log->Warn("link {}: a mover asked its local collision sets to reach {:.1f} m, which holds {} static triangles, more "
              "than {}; they keep reaching {:.1f} m, so the aperture is solid to that mover",
              LinkIdToString(entry.Id), entry.AskedReach, triangles, MaxTriangles, ReachMargin);
}

void LocalCollisionSets::ReportReachPastMaximum(const Entry& entry, float metres)
{
    if (!FirstReport(entry.Id, Report::ReachPastMaximum))
        return;
    Log->Warn("link {}: a mover asked its local collision sets to reach {:.1f} m, more than the {:.1f} m a mover may "
              "ask for; they keep reaching {:.1f} m, so the aperture is solid to that mover",
              LinkIdToString(entry.Id), metres, MaxAskedReach, entry.Reach);
}

void LocalCollisionSets::BuildIfPending(LinkId link)
{
    Entry* entry = FindEntry(link);
    if (entry == nullptr || (entry->Status != State::Pending && !entry->Stale))
        return;
    Outcomes.clear();
    Build(*entry);
}

std::span<const LocalCollisionSets::BuildOutcome> LocalCollisionSets::BuildPending()
{
    for (const Aabb3d& changed : Physics.TakeStaticChanges())
        MarkStale(changed);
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
    return StaticCollisionSource{ .UsesLocalSet = true, .LocalSet = SideOf(*entry, key.Side).Body };
}

std::size_t LocalCollisionSets::BuiltLinks() const
{
    return static_cast<std::size_t>(Stats_.Alive / 2);
}

LocalCollisionChoice LocalCollisionSets::Choose(std::optional<LocalCollisionKey> held,
                                                const LocalCollisionMotion& motion,
                                                const ApertureClosed& closed) const
{
    const auto isClosed = [&](const ApertureFrame& frame, LocalCollisionKey at) {
        return closed && ApertureFacesUp(frame, motion.Up) && closed(at);
    };
    const auto use = [&](const Entry& entry, const Side& side, LocalCollisionKey at) {
        if (!BoxWithinApertureReach(side.Frame, motion.Probed, entry.Reach))
            return LocalCollisionChoice{ .At = at, .BeyondReach = true };
        return LocalCollisionChoice{ .Source = { .UsesLocalSet = true, .LocalSet = side.Body },
                                     .At = at,
                                     .FloorOpening = ApertureFacesUp(side.Frame, motion.Up) ? &side.Frame : nullptr };
    };
    if (held)
    {
        const Entry* entry = FindEntry(held->Link);
        if (entry == nullptr || entry->Status != State::Built)
            return {};
        const Side& side = SideOf(*entry, held->Side);
        if (!isClosed(side.Frame, *held))
            return use(*entry, side, *held);
    }
    for (const Entry& entry : Entries)
    {
        if (entry.Status != State::Built)
            continue;
        for (const DockSide which : { DockSide::A, DockSide::B })
        {
            const Side& side = SideOf(entry, which);
            const LocalCollisionKey at{ entry.Id, which };
            if (BoxReachesApertureFromFront(side.Frame, motion.Centre, motion.Swept) && !isClosed(side.Frame, at))
                return use(entry, side, at);
        }
    }
    return {};
}
