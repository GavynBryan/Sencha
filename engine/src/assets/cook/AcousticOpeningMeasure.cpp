#include "AcousticOpeningMeasure.h"

#include <core/containers/UnionFind.h>
#include <jobs/ForEachIndex.h>
#include <math/geometry/3d/OrthonormalBasis.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numeric>
#include <optional>
#include <tuple>

namespace
{
    // Lines tried along each side of an opening's rectangle.
    constexpr std::uint32_t kLines = 24;

    // How far each line runs either side of the plane, in smallest cells: past the
    // wall around the opening, wherever in it the two nodes were parted.
    constexpr float kLineReach = 2.0f;

    // Below this share of their summed size, faces that point every way cancel out:
    // the meeting wraps around a corner and is more than one opening.
    constexpr float kFacesAgree = 0.5f;

    // The cosine within which a surface beside the opening is the wall it is in.
    constexpr float kWallFacing = 0.7f;
    // The share of the lines that must strike a wall for it to place the opening, and
    // the metres within which they strike one face.
    constexpr float kWallShare = 0.03f;
    constexpr float kOneFace = 0.05f;
    // How far past a wall's faces a line must be clear to be through it, in smallest cells.
    constexpr float kPastWall = 0.25f;

    // The part of a cell face across which node A's air meets node B's.
    struct MeetingFace
    {
        std::uint32_t NodeA = 0;
        std::uint32_t NodeB = 0;
        Aabb3d Bounds;    // no thickness along the axis it faces
        Vec3d AreaNormal; // from A into B
        std::uint32_t Direction = 0;  // 0 to 5, for the axis and which way along it
    };

    using Meeting = std::vector<MeetingFace>;

    MeetingFace FaceOf(const AirJoin& join, const AirGraph& graph, const DividedCells& cells,
                       const AirGrouping& grouping)
    {
        std::uint32_t from = join.A;
        std::uint32_t to = join.B;
        if (grouping.NodeOfPoint[from] > grouping.NodeOfPoint[to])
            std::swap(from, to);
        const AcousticLattice& lattice = cells.Cells.Lattice;
        const Aabb3d a = lattice.BoundsOf(cells.Cubes[graph.Points[from].Cell]);
        const Aabb3d b = lattice.BoundsOf(cells.Cubes[graph.Points[to].Cell]);

        MeetingFace face;
        face.NodeA = grouping.NodeOfPoint[from];
        face.NodeB = grouping.NodeOfPoint[to];
        for (int axis = 0; axis < 3; ++axis)
        {
            face.Bounds.Min[axis] = std::max(a.Min[axis], b.Min[axis]);
            face.Bounds.Max[axis] = std::min(a.Max[axis], b.Max[axis]);
            if (a.Max[axis] <= b.Min[axis] || b.Max[axis] <= a.Min[axis])
            {
                const bool ahead = a.Max[axis] <= b.Min[axis];
                face.AreaNormal[axis] = ahead ? join.Area : -join.Area;
                face.Direction = static_cast<std::uint32_t>(axis) * 2 + (ahead ? 1u : 0u);
            }
        }
        return face;
    }

    // Splits faces between one pair of nodes into the groups that touch.
    std::vector<Meeting> SplitWhereApart(Meeting faces)
    {
        std::ranges::stable_sort(faces, {}, [](const MeetingFace& face) { return face.Bounds.Min.X; });
        UnionFind groups(faces.size());
        for (std::uint32_t i = 0; i < faces.size(); ++i)
            for (std::uint32_t j = i + 1; j < faces.size() && faces[j].Bounds.Min.X <= faces[i].Bounds.Max.X; ++j)
                if (faces[i].Bounds.Intersects(faces[j].Bounds))
                    groups.Join(i, j);

        std::vector<Meeting> meetings;
        std::vector<std::uint32_t> meetingOf(faces.size());
        for (std::uint32_t i = 0; i < faces.size(); ++i)
        {
            const std::uint32_t first = groups.Find(i);
            if (first == i)
            {
                meetingOf[i] = static_cast<std::uint32_t>(meetings.size());
                meetings.emplace_back();
            }
            meetings[meetingOf[first]].push_back(faces[i]);
        }
        return meetings;
    }

    Vec3d AreaNormalOf(const Meeting& meeting)
    {
        return std::accumulate(meeting.begin(), meeting.end(), Vec3d(), [](const Vec3d& sum, const MeetingFace& face)
                               { return sum + face.AreaNormal; });
    }

    bool WrapsAround(const Meeting& meeting)
    {
        const float area = std::accumulate(meeting.begin(), meeting.end(), 0.0f, [](float sum, const MeetingFace& face)
                                           { return sum + face.AreaNormal.Magnitude(); });
        return AreaNormalOf(meeting).Magnitude() < kFacesAgree * area;
    }

    void AppendMeetings(const Meeting& faces, std::vector<Meeting>& meetings)
    {
        for (Meeting& meeting : SplitWhereApart(faces))
        {
            if (!WrapsAround(meeting))
            {
                meetings.push_back(std::move(meeting));
                continue;
            }
            std::array<Meeting, 6> byDirection;
            for (const MeetingFace& face : meeting)
                byDirection[face.Direction].push_back(face);
            for (const Meeting& facing : byDirection)
                std::ranges::move(SplitWhereApart(facing), std::back_inserter(meetings));
        }
    }

    std::vector<Meeting> FindMeetings(const AirGraph& graph, const DividedCells& cells, const AirGrouping& grouping)
    {
        Meeting faces;
        for (const AirJoin& join : graph.Joins)
        {
            const std::uint32_t a = grouping.NodeOfPoint[join.A];
            const std::uint32_t b = grouping.NodeOfPoint[join.B];
            if (a != b && a != kNoAcousticNode && b != kNoAcousticNode)
                faces.push_back(FaceOf(join, graph, cells, grouping));
        }
        const auto pair = [](const MeetingFace& face) { return std::pair(face.NodeA, face.NodeB); };
        std::ranges::stable_sort(faces, {}, pair);

        std::vector<Meeting> meetings;
        for (auto first = faces.begin(); first != faces.end();)
        {
            const auto last = std::find_if(first, faces.end(), [&](const MeetingFace& face)
                                           { return pair(face) != pair(*first); });
            AppendMeetings(Meeting(first, last), meetings);
            first = last;
        }
        return meetings;
    }

    // The rectangle through `on` square to `normal` that covers the meeting with `margin` to spare.
    ApertureFrame FrameAround(const Meeting& meeting, const Vec3d& on, const Vec3d& normal, float margin)
    {
        ApertureFrame frame{ .Origin = on, .Normal = normal };
        constexpr float kLiesFlat = 0.9f;
        if (std::abs(normal.Y) < kLiesFlat)
        {
            frame.Up = (Vec3d::Up() - normal * normal.Y).Normalized();
            frame.Right = normal.Cross(frame.Up);
        }
        else
            std::tie(frame.Right, frame.Up) = OrthonormalBasisOf(normal);

        Vec2d low(0.0f, 0.0f);
        Vec2d high(0.0f, 0.0f);
        for (const MeetingFace& face : meeting)
        {
            const ApertureInterval across = BoxSupportInterval(face.Bounds, on, frame.Right);
            const ApertureInterval up = BoxSupportInterval(face.Bounds, on, frame.Up);
            low = Vec2d(std::min(low.X, across.Near), std::min(low.Y, up.Near));
            high = Vec2d(std::max(high.X, across.Far), std::max(high.Y, up.Far));
        }
        frame.Origin += frame.Right * ((low.X + high.X) * 0.5f) + frame.Up * ((low.Y + high.Y) * 0.5f);
        frame.HalfExtents = (high - low) * 0.5f + Vec2d(margin, margin);
        return frame;
    }

    // Calls visit(coordinates, place) for the middle of each part of the frame's rectangle.
    template <typename Visit>
    void ForEachLine(const ApertureFrame& frame, const Visit& visit)
    {
        for (std::uint32_t v = 0; v < kLines; ++v)
            for (std::uint32_t u = 0; u < kLines; ++u)
            {
                const Vec2d share((static_cast<float>(u) + 0.5f) * 2.0f / static_cast<float>(kLines) - 1.0f,
                                  (static_cast<float>(v) + 0.5f) * 2.0f / static_cast<float>(kLines) - 1.0f);
                const Vec2d at(share.X * frame.HalfExtents.X, share.Y * frame.HalfExtents.Y);
                visit(at, frame.Origin + frame.Right * at.X + frame.Up * at.Y);
            }
    }

    // One face of the wall an opening is in.
    struct WallFace
    {
        float Distance = 0.0f;  // along the opening's normal from its plane
        Vec3d Normal;           // summed over the lines that struck it, and along the opening's
    };

    // Looks back at the opening from `side` of it, -1 or 1. The wall is what most lines strike at one
    // distance; a crate in front of it is struck by fewer.
    std::optional<WallFace> FindWallFace(const TriangleBvh& surfaces, const ApertureFrame& frame, float reach, float side)
    {
        std::vector<WallFace> strikes;
        const Vec3d outward = frame.Normal * side;
        ForEachLine(frame, [&](const Vec2d&, const Vec3d& place)
        {
            TriangleBvhHit hit;
            if (surfaces.FirstHit(place + outward * reach, -outward, reach * 2.0f, hit) && !hit.Backface
                && hit.Normal.Dot(outward) >= kWallFacing)
                strikes.push_back({ side * (reach - static_cast<float>(hit.T)), hit.Normal * side });
        });
        std::ranges::stable_sort(strikes, {}, &WallFace::Distance);

        std::span<const WallFace> wall;
        std::size_t last = 0;
        for (std::size_t first = 0; first < strikes.size(); ++first)
        {
            while (last < strikes.size() && strikes[last].Distance <= strikes[first].Distance + kOneFace)
                ++last;
            if (last - first > wall.size())
                wall = std::span(strikes).subspan(first, last - first);
        }
        if (static_cast<float>(wall.size()) < kWallShare * static_cast<float>(kLines * kLines))
            return std::nullopt;

        WallFace mean;
        for (const WallFace& strike : wall)
        {
            mean.Distance += strike.Distance / static_cast<float>(wall.size());
            mean.Normal += strike.Normal;
        }
        return mean;
    }

    // Shrinks the frame to what is open and measures it. Nothing when no line gets through.
    std::optional<AcousticOpening> MeasureOpenPart(const AcousticZone& zone, const MeetingFace& between,
                                                   const ApertureFrame& frame, float reach)
    {
        std::uint32_t open = 0;
        Vec2d low = frame.HalfExtents;
        Vec2d high = -frame.HalfExtents;
        ForEachLine(frame, [&](const Vec2d& at, const Vec3d& place)
        {
            if (zone.Surfaces.SegmentOccluded(place - frame.Normal * reach, place + frame.Normal * reach))
                return;
            const std::uint32_t node = FindAcousticNode(zone, place);
            if (node != between.NodeA && node != between.NodeB)
                return;
            ++open;
            low = Vec2d(std::min(low.X, at.X), std::min(low.Y, at.Y));
            high = Vec2d(std::max(high.X, at.X), std::max(high.Y, at.Y));
        });
        if (open == 0)
            return std::nullopt;

        const Vec2d part = frame.HalfExtents * (2.0f / static_cast<float>(kLines));
        const Vec2d middle = (low + high) * 0.5f;
        AcousticOpening opening{ .NodeA = between.NodeA, .NodeB = between.NodeB, .Frame = frame };
        opening.Frame.Origin += frame.Right * middle.X + frame.Up * middle.Y;
        opening.Frame.HalfExtents = (high - low + part) * 0.5f;
        opening.Area = static_cast<float>(open) * part.X * part.Y;
        return opening;
    }

    std::optional<AcousticOpening> MeasureMeeting(const Meeting& meeting, const AcousticZone& zone)
    {
        const float step = zone.Cells.Lattice.Step;
        const float reach = step * kLineReach;
        Vec3d normal = AreaNormalOf(meeting).Normalized();
        Vec3d on;
        float area = 0.0f;
        for (const MeetingFace& face : meeting)
        {
            on += face.Bounds.Center() * face.AreaNormal.Magnitude();
            area += face.AreaNormal.Magnitude();
        }
        on = on / area;

        // The nodes part somewhere in the doorway; the wall says which way it faces, then where it is.
        float depth = 0.0f;
        float past = step;
        constexpr int kSettle = 2;
        for (int round = 0; round < kSettle; ++round)
        {
            const ApertureFrame frame = FrameAround(meeting, on, normal, step);
            const std::optional<WallFace> nearer = FindWallFace(zone.Surfaces, frame, reach, -1.0f);
            const std::optional<WallFace> farther = FindWallFace(zone.Surfaces, frame, reach, 1.0f);
            if (!nearer && !farther)
                break;
            const WallFace low = nearer ? *nearer : *farther;
            const WallFace high = farther ? *farther : low;
            on = frame.Origin + normal * ((low.Distance + high.Distance) * 0.5f);
            normal = (low.Normal + high.Normal).Normalized();
            depth = std::max(0.0f, high.Distance - low.Distance);
            past = depth * 0.5f + step * kPastWall;
        }
        std::optional<AcousticOpening> opening =
            MeasureOpenPart(zone, meeting.front(), FrameAround(meeting, on, normal, step), past);
        if (opening)
            opening->Depth = depth;
        return opening;
    }
}

MeasuredOpenings MeasureOpenings(const AirGraph& graph, const DividedCells& cells, const AirGrouping& grouping,
                                 const AcousticZone& zone, JobSystem* jobs)
{
    const std::vector<Meeting> meetings = FindMeetings(graph, cells, grouping);
    std::vector<std::optional<AcousticOpening>> openings(meetings.size());
    ForEachIndex(jobs, static_cast<std::uint32_t>(meetings.size()), 1,
                 [&](std::uint32_t i) { openings[i] = MeasureMeeting(meetings[i], zone); });

    MeasuredOpenings measured;
    for (const std::optional<AcousticOpening>& opening : openings)
        if (opening)
            measured.Openings.push_back(*opening);
        else
            ++measured.GapsLeftOut;
    return measured;
}
