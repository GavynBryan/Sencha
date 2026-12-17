#include <physics/LocalCollisionSets.h>

#include <core/logging/Logger.h>
#include <math/geometry/3d/Plane.h>
#include <math/geometry/3d/TriangleClip.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <zone/ResolvedLinks.h>

#include <algorithm>
#include <array>
#include <utility>

namespace
{
    // The frame moved CollisionCut out in front of its plane.
    ApertureFrame CutFrame(const ApertureFrame& frame)
    {
        ApertureFrame cut = frame;
        cut.Origin = frame.Origin + frame.Normal * ApertureTolerance::CollisionCut;
        return cut;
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

SourcedTriangles LocalCollisionTriangles(const SourcedTriangles& nearTriangles, const ApertureFrame& near,
                                         const SourcedTriangles& farTriangles, const ApertureFrame& far,
                                         const Transform3f& farToNear)
{
    SourcedTriangles set;
    const Aabb3d nearReach = LocalCollisionReach(near);
    const ApertureFrame nearCut = CutFrame(near);
    AppendCutRuns(
        nearTriangles,
        [&](std::span<const Vec3d> run) { return CutTrianglesBehindAperture(ClipTriangles(run, nearReach), nearCut); },
        false, [](const Vec3d& corner) { return corner; }, set);
    const Aabb3d farReach = LocalCollisionReach(far);
    const ApertureFrame farCut = CutFrame(far);
    const Plane ahead = Plane::FromNormalAndPoint(farCut.Normal, farCut.Origin);
    AppendCutRuns(
        farTriangles, [&](std::span<const Vec3d> run) { return ClipTriangles(ClipTriangles(run, farReach), ahead); },
        true, [&](const Vec3d& corner) { return farToNear.TransformPoint(corner); }, set);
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
        held->Stale = true;
    held->Wanted = true;
    held->AToB = link.AToB;
    held->BToA = link.BToA;
    held->A.Frame = link.FrameA;
    held->A.Reach = LocalCollisionReach(link.FrameA);
    held->B.Frame = link.FrameB;
    held->B.Reach = LocalCollisionReach(link.FrameB);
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
        if (entry.A.Reach.Intersects(changed) || entry.B.Reach.Intersects(changed))
            entry.Stale = true;
}

// Between the mark and this build the old sets stay in use. They are released
// here, before the new ones are made, so a link never needs more of the world's bodies
// than its two, and a rebuild at a full pool cannot be refused for its own old sets.
void LocalCollisionSets::Build(Entry& entry)
{
    entry.Stale = false;
    ++Stats_.Builds;
    SourcedTriangles aroundA;
    SourcedTriangles aroundB;
    Physics.CollectStaticTriangles(entry.A.Reach, aroundA);
    Physics.CollectStaticTriangles(entry.B.Reach, aroundB);
    const std::array<SourcedTriangles, 2> triangles{
        LocalCollisionTriangles(aroundA, entry.A.Frame, aroundB, entry.B.Frame, entry.BToA),
        LocalCollisionTriangles(aroundB, entry.B.Frame, aroundA, entry.A.Frame, entry.AToB),
    };
    const std::size_t largest = std::max(triangles[0].Sources.size(), triangles[1].Sources.size());
    Outcomes.push_back(BuildOutcome{ .Link = entry.Id, .Triangles = largest });

    bool failed = largest > MaxTriangles;
    if (failed)
        ++Stats_.OverTriangleCap;
    for (std::size_t index = 0; index < triangles.size() && !failed; ++index)
        if (const DockSide side = index == 0 ? DockSide::A : DockSide::B;
            ApertureEmbeddedInSurface(triangles[index].Corners, (index == 0 ? entry.A : entry.B).Frame))
        {
            ++Stats_.EmbeddedApertures;
            ReportEmbedded(entry.Id, side);
        }

    Release(entry);
    for (std::size_t index = 0; index < triangles.size() && !failed; ++index)
    {
        Side& made = index == 0 ? entry.A : entry.B;
        const CollisionShapeCache::MeshBuild mesh = Shapes.BuildMesh(triangles[index].Corners);
        if (mesh.Status == CollisionShapeCache::MeshBuildStatus::NoTriangles)
            continue;
        made.Shape = mesh.Shape;
        BodyDesc desc;
        desc.MeshShape = made.Shape;
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::LocalCollision;
        desc.UserData = PackEntity(EntityId{});
        desc.TriangleSources = triangles[index].Sources;
        made.Body = made.Shape.IsValid() ? Physics.AddBody(desc) : PhysicsBodyId{};
        if (!made.Body.IsValid())
        {
            ++Stats_.BuildFailures;
            failed = true;
        }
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
    const Side& side = key.Side == DockSide::A ? entry->A : entry->B;
    return StaticCollisionSource{ .UsesLocalSet = true, .LocalSet = side.Body };
}

std::size_t LocalCollisionSets::BuiltLinks() const
{
    return static_cast<std::size_t>(Stats_.Alive / 2);
}

LocalCollisionChoice LocalCollisionSets::Choose(std::optional<LocalCollisionKey> held,
                                                const LocalCollisionMotion& motion) const
{
    const auto use = [&](const Entry& entry, DockSide side) {
        const Side& at = side == DockSide::A ? entry.A : entry.B;
        if (BoxWithinApertureReach(at.Frame, motion.Probed, ReachMargin))
            return LocalCollisionChoice{ .Source = { .UsesLocalSet = true, .LocalSet = at.Body } };
        return LocalCollisionChoice{ .BeyondReach = true };
    };
    if (held)
    {
        const Entry* entry = FindEntry(held->Link);
        return entry != nullptr && entry->Status == State::Built ? use(*entry, held->Side) : LocalCollisionChoice{};
    }
    for (const Entry& entry : Entries)
    {
        if (entry.Status != State::Built)
            continue;
        if (BoxReachesApertureFromFront(entry.A.Frame, motion.Centre, motion.Swept))
            return use(entry, DockSide::A);
        if (BoxReachesApertureFromFront(entry.B.Frame, motion.Centre, motion.Swept))
            return use(entry, DockSide::B);
    }
    return {};
}
