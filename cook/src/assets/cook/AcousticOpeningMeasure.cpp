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
#include <span>
#include <tuple>

namespace
{
    // Lines tried along each side of an opening's rectangle.
    constexpr std::uint32_t kLines = 24;
    constexpr std::uint32_t kAllLines = kLines * kLines;

    // How far each line runs either side of the plane, in smallest cells: past the
    // wall around the opening, wherever in it the two nodes were parted.
    constexpr float kLineReach = 2.0f;

    // The share of their summed size that faces come to once those that point opposite ways cancel
    // out. Below the first the meeting wraps around something; below the second it faces no way at all.
    constexpr float kFacesAgree = 0.5f;
    constexpr float kFacesCancel = 0.1f;

    // The cosine within which a surface beside the opening is the wall it is in.
    constexpr float kWallFacing = 0.7f;
    // The share of the lines that must strike a wall for it to place the opening, and
    // the metres within which they strike one face.
    constexpr float kWallShare = 0.03f;
    constexpr float kOneFace = 0.05f;
    // How far past a wall's faces a line must be clear to be through it, in smallest cells.
    constexpr float kPastWall = 0.25f;
    // Metres outside a wall's faces where what shuts the opening in it can still stand: less than kBlockerReach.
    constexpr float kPartingBesideWall = 0.3f;

    // The part of a cell face across which node A's air meets node B's.
    struct MeetingFace
    {
        std::uint32_t NodeA = 0;
        std::uint32_t NodeB = 0;
        Aabb3d Bounds;    // no thickness along the axis it faces
        Vec3d AirA;       // the points of air it joins; a thin wall can leave other air by the same face
        Vec3d AirB;
        Vec3d AreaNormal; // from A into B
        std::uint32_t Direction = 0;  // 0 to 5, for the axis and which way along it
        std::uint32_t Parting = kNoParting;

        [[nodiscard]] bool Joins(std::uint32_t node) const { return node == NodeA || node == NodeB; }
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
        face.Parting = join.Parting;
        face.AirA = graph.Points[from].Position;
        face.AirB = graph.Points[to].Position;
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

    // The axis along which the faces lie most spread out.
    int WidestAxisOf(const Meeting& faces)
    {
        Aabb3d all = Aabb3d::Empty();
        for (const MeetingFace& face : faces)
            all.ExpandToInclude(face.Bounds);
        const Vec3d size = all.Size();
        const int widerOfFirst = size.Y > size.X ? 1 : 0;
        return size.Z > size[widerOfFirst] ? 2 : widerOfFirst;
    }

    // Splits faces between one pair of nodes into the groups that touch.
    std::vector<Meeting> SplitWhereApart(Meeting faces)
    {
        const int along = WidestAxisOf(faces);
        std::ranges::stable_sort(faces, {}, [&](const MeetingFace& face) { return face.Bounds.Min[along]; });
        UnionFind groups(faces.size());
        for (std::uint32_t i = 0; i < faces.size(); ++i)
            for (std::uint32_t j = i + 1; j < faces.size() && faces[j].Bounds.Min[along] <= faces[i].Bounds.Max[along]; ++j)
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

    // The area normals of its faces, added up.
    Vec3d SummedNormalOf(const Meeting& meeting)
    {
        return std::accumulate(meeting.begin(), meeting.end(), Vec3d(), [](const Vec3d& sum, const MeetingFace& face)
                               { return sum + face.AreaNormal; });
    }

    float AreaOf(const Meeting& meeting)
    {
        return std::accumulate(meeting.begin(), meeting.end(), 0.0f, [](float sum, const MeetingFace& face)
                               { return sum + face.AreaNormal.Magnitude(); });
    }

    float AgreementOf(const Meeting& meeting)
    {
        return SummedNormalOf(meeting).Magnitude() / AreaOf(meeting);
    }

    std::vector<Meeting> SplitByDirection(const Meeting& meeting)
    {
        std::array<Meeting, 6> byDirection;
        for (const MeetingFace& face : meeting)
            byDirection[face.Direction].push_back(face);
        std::vector<Meeting> parts;
        for (const Meeting& facing : byDirection)
            std::ranges::move(SplitWhereApart(facing), std::back_inserter(parts));
        return parts;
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
            std::ranges::move(SplitWhereApart(Meeting(first, last)), std::back_inserter(meetings));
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

    // One of the lines that measure a frame: where it crosses the frame's plane.
    struct MeasuringLine
    {
        Vec2d At;  // from the frame's centre, along Right and Up
        Vec3d Place;
    };

    // The middle of one part of the frame's rectangle, cut into kLines each way. Rows run along Right.
    MeasuringLine LineOf(const ApertureFrame& frame, std::uint32_t index)
    {
        constexpr float kPart = 2.0f / static_cast<float>(kLines);
        const Vec2d share((static_cast<float>(index % kLines) + 0.5f) * kPart - 1.0f,
                          (static_cast<float>(index / kLines) + 0.5f) * kPart - 1.0f);
        const Vec2d at(share.X * frame.HalfExtents.X, share.Y * frame.HalfExtents.Y);
        return { at, AperturePoint(frame, at) };
    }

    // One face of the wall an opening is in.
    struct WallFace
    {
        float Distance = 0.0f;  // along the opening's normal, from the middle of its frame to the face's plane
        Vec3d Normal;           // summed over the lines that struck it, and along the opening's
    };

    // Looks back at the opening from `side` of it, -1 or 1. The wall is the plane most lines strike, even
    // where the frame is not yet square to it; a crate in front of it is struck by fewer. What only a
    // third node's air sees is another wall.
    std::optional<WallFace> FindWallFace(const AcousticZone& zone, const MeetingFace& between, const ApertureFrame& frame,
                                         float reach, float side)
    {
        std::vector<WallFace> strikes;
        const Vec3d outward = frame.Normal * side;
        for (std::uint32_t line = 0; line < kAllLines; ++line)
        {
            TriangleBvhHit hit;
            const Vec3d from = LineOf(frame, line).Place + outward * reach;
            if (!zone.Surfaces.FirstHit(from, -outward, reach * 2.0f, hit) || hit.Backface
                || hit.Normal.Dot(outward) < kWallFacing || !between.Joins(FindAcousticNode(zone, from)))
                continue;
            const Vec3d struck = from - outward * static_cast<float>(hit.T);
            strikes.push_back({ (struck - frame.Origin).Dot(hit.Normal) / frame.Normal.Dot(hit.Normal), hit.Normal * side });
        }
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
        if (static_cast<float>(wall.size()) < kWallShare * static_cast<float>(kAllLines))
            return std::nullopt;

        WallFace mean;
        for (const WallFace& strike : wall)
        {
            mean.Distance += strike.Distance / static_cast<float>(wall.size());
            mean.Normal += strike.Normal;
        }
        return mean;
    }

    // The wall an opening is in: its face on node A's side, and the one on node B's. One face stands for
    // both where the other is not near.
    struct WallAround
    {
        WallFace SideA;
        WallFace SideB;

        [[nodiscard]] float Middle() const { return (SideA.Distance + SideB.Distance) * 0.5f; }
        [[nodiscard]] float Depth() const { return std::max(0.0f, SideB.Distance - SideA.Distance); }
        [[nodiscard]] Vec3d Normal() const { return (SideA.Normal + SideB.Normal).Normalized(); }
    };

    std::optional<WallAround> FindWallAround(const AcousticZone& zone, const MeetingFace& between, const ApertureFrame& frame,
                                             float reach)
    {
        const std::optional<WallFace> sideA = FindWallFace(zone, between, frame, reach, -1.0f);
        const std::optional<WallFace> sideB = FindWallFace(zone, between, frame, reach, 1.0f);
        if (!sideA && !sideB)
            return std::nullopt;
        return WallAround{ sideA ? *sideA : *sideB, sideB ? *sideB : *sideA };
    }

    // Which of a frame's lines something is true of.
    using LineSet = std::array<bool, kAllLines>;

    // The lines that get from one node's air to the other's.
    LineSet FindOpenLines(const AcousticZone& zone, const MeetingFace& between, const ApertureFrame& frame, float reach)
    {
        LineSet open{};
        for (std::uint32_t line = 0; line < kAllLines; ++line)
        {
            const Vec3d place = LineOf(frame, line).Place;
            if (zone.Surfaces.AirSegmentOccluded(place - frame.Normal * reach, place + frame.Normal * reach))
                continue;
            open[line] = between.Joins(FindAcousticNode(zone, place));
        }
        return open;
    }

    // The lines that pass through one of the meeting's faces, in sight of the air that meets there.
    LineSet FindLinesThrough(const TriangleBvh& surfaces, const Meeting& meeting, const ApertureFrame& frame)
    {
        LineSet through{};
        const Vec2d halfPart = frame.HalfExtents * (1.0f / static_cast<float>(kLines));
        for (const MeetingFace& face : meeting)
        {
            const ApertureInterval across = BoxSupportInterval(face.Bounds, frame.Origin, frame.Right);
            const ApertureInterval up = BoxSupportInterval(face.Bounds, frame.Origin, frame.Up);
            for (std::uint32_t line = 0; line < kAllLines; ++line)
            {
                const auto [at, place] = LineOf(frame, line);
                through[line] = through[line]
                    || (at.X >= across.Near - halfPart.X && at.X <= across.Far + halfPart.X
                        && at.Y >= up.Near - halfPart.Y && at.Y <= up.Far + halfPart.Y
                        && (!surfaces.AirSegmentOccluded(face.AirA, place)
                            || !surfaces.AirSegmentOccluded(face.AirB, place)));
            }
        }
        return through;
    }

    // Leaves out what is open but joins no line of `from` through the air of the frame's plane: another
    // hole near this one, with a meeting of its own, or what is past a wall that stands across the frame.
    LineSet KeepConnected(const TriangleBvh& surfaces, const ApertureFrame& frame, const LineSet& open,
                          const LineSet& from)
    {
        LineSet kept{};
        std::vector<std::uint32_t> next;
        const auto keep = [&](std::uint32_t line)
        {
            kept[line] = true;
            next.push_back(line);
        };
        for (std::uint32_t line = 0; line < kAllLines; ++line)
            if (open[line] && from[line])
                keep(line);
        while (!next.empty())
        {
            const std::uint32_t line = next.back();
            next.pop_back();
            const auto reach = [&](std::uint32_t beside)
            {
                if (open[beside] && !kept[beside]
                    && !surfaces.AirSegmentOccluded(LineOf(frame, line).Place, LineOf(frame, beside).Place))
                    keep(beside);
            };
            if (line % kLines > 0)
                reach(line - 1);
            if (line % kLines + 1 < kLines)
                reach(line + 1);
            if (line >= kLines)
                reach(line - kLines);
            if (line + kLines < kAllLines)
                reach(line + kLines);
        }
        return kept;
    }

    // Shrinks the frame to what is open and measures it. Nothing when no line gets through.
    std::optional<AcousticOpening> MeasureOpenPart(const AcousticZone& zone, const Meeting& meeting,
                                                   const ApertureFrame& frame, float reach)
    {
        const MeetingFace& between = meeting.front();
        const LineSet open = KeepConnected(zone.Surfaces, frame, FindOpenLines(zone, between, frame, reach),
                                           FindLinesThrough(zone.Surfaces, meeting, frame));
        Vec2d low = frame.HalfExtents;
        Vec2d high = -frame.HalfExtents;
        for (std::uint32_t line = 0; line < kAllLines; ++line)
        {
            if (!open[line])
                continue;
            const Vec2d at = LineOf(frame, line).At;
            low = Vec2d(std::min(low.X, at.X), std::min(low.Y, at.Y));
            high = Vec2d(std::max(high.X, at.X), std::max(high.Y, at.Y));
        }
        const auto count = std::ranges::count(open, true);
        if (count == 0)
            return std::nullopt;

        const Vec2d part = frame.HalfExtents * (2.0f / static_cast<float>(kLines));
        const Vec2d middle = (low + high) * 0.5f;
        AcousticOpening opening{ .NodeA = between.NodeA, .NodeB = between.NodeB, .Frame = frame };
        opening.Frame.Origin += frame.Right * middle.X + frame.Up * middle.Y;
        opening.Frame.HalfExtents = (high - low + part) * 0.5f;
        opening.Area = static_cast<float>(count) * part.X * part.Y;
        return opening;
    }

    // The plane an opening is measured in, and how far through the wall it goes.
    struct OpeningPlane
    {
        Vec3d On;
        Vec3d Normal;
        float Depth = 0.0f;
        float Past = 0.0f;  // how far each line runs either side of it
        bool InWall = false;
    };

    // The nodes part somewhere in the doorway; the wall says which way it faces, then where it is.
    OpeningPlane FindPlaneOf(const Meeting& meeting, const AcousticZone& zone)
    {
        const float step = zone.Cells.Lattice.Step;
        OpeningPlane plane{ .On = {}, .Normal = SummedNormalOf(meeting).Normalized(), .Past = step };
        for (const MeetingFace& face : meeting)
            plane.On += face.Bounds.Center() * face.AreaNormal.Magnitude();
        plane.On = plane.On / AreaOf(meeting);

        constexpr int kSettle = 2;
        for (int round = 0; round < kSettle; ++round)
        {
            const ApertureFrame frame = FrameAround(meeting, plane.On, plane.Normal, step);
            const std::optional<WallAround> wall = FindWallAround(zone, meeting.front(), frame, step * kLineReach);
            if (!wall)
                break;
            plane = { .On = frame.Origin + plane.Normal * wall->Middle(),
                      .Normal = wall->Normal(),
                      .Depth = wall->Depth(),
                      .Past = wall->Depth() * 0.5f + step * kPastWall,
                      .InWall = true };
        }
        return plane;
    }

    std::optional<AcousticOpening> MeasureInPlane(const Meeting& meeting, const OpeningPlane& plane,
                                                  const AcousticZone& zone)
    {
        const ApertureFrame frame = FrameAround(meeting, plane.On, plane.Normal, zone.Cells.Lattice.Step);
        std::optional<AcousticOpening> opening = MeasureOpenPart(zone, meeting, frame, plane.Past);
        if (opening)
            opening->Depth = plane.Depth;
        return opening;
    }

    // A node can come a little way out of a doorway, and then meets the next on every side of what came
    // out. That is still the one doorway.
    std::optional<AcousticOpening> MeasureDoorwayWithin(const Meeting& meeting, const AcousticZone& zone)
    {
        if (AgreementOf(meeting) < kFacesCancel)
            return std::nullopt;
        const OpeningPlane plane = FindPlaneOf(meeting, zone);
        return plane.InWall ? MeasureInPlane(meeting, plane, zone) : std::nullopt;
    }

    // In the wall around the parting or, where the wall goes on past it as in a long passage, where the parting stands.
    OpeningPlane FindPlaneAt(const ApertureFrame& parting, const Meeting& meeting, const AcousticZone& zone)
    {
        const OpeningPlane inWall = FindPlaneOf(meeting, zone);
        const float beside = std::abs((parting.Origin - inWall.On).Dot(inWall.Normal)) - inWall.Depth * 0.5f;
        if (inWall.InWall && beside <= kPartingBesideWall)
            return inWall;
        const bool leadsBack = parting.Normal.Dot(SummedNormalOf(meeting)) < 0.0f;
        return { .On = parting.Origin,
                 .Normal = leadsBack ? -parting.Normal : parting.Normal,
                 .Past = zone.Cells.Lattice.Step };
    }

    MeasuredOpenings MeasureMeeting(const Meeting& meeting, const AcousticZone& zone,
                                    std::span<const ApertureFrame> partings)
    {
        const auto parted = std::ranges::find_if(meeting, [](const MeetingFace& face) { return face.Parting != kNoParting; });
        if (parted != meeting.end())
            if (const std::optional<AcousticOpening> opening =
                    MeasureInPlane(meeting, FindPlaneAt(partings[parted->Parting], meeting, zone), zone))
                return { .Openings = { *opening } };

        std::vector<Meeting> parts{ meeting };
        if (AgreementOf(meeting) < kFacesAgree)
        {
            if (const std::optional<AcousticOpening> doorway = MeasureDoorwayWithin(meeting, zone))
                return { .Openings = { *doorway } };
            parts = SplitByDirection(meeting);
        }
        MeasuredOpenings measured;
        for (const Meeting& part : parts)
            if (const std::optional<AcousticOpening> opening = MeasureInPlane(part, FindPlaneOf(part, zone), zone))
                measured.Openings.push_back(*opening);
            else
                ++measured.GapsLeftOut;
        return measured;
    }
}

MeasuredOpenings MeasureOpenings(const AirGraph& graph, const DividedCells& cells, const AirGrouping& grouping,
                                 const AcousticZone& zone, std::span<const ApertureFrame> partings, JobSystem* jobs)
{
    const std::vector<Meeting> meetings = FindMeetings(graph, cells, grouping);
    std::vector<MeasuredOpenings> ofMeeting(meetings.size());
    ForEachIndex(jobs, static_cast<std::uint32_t>(meetings.size()), 1,
                 [&](std::uint32_t i) { ofMeeting[i] = MeasureMeeting(meetings[i], zone, partings); });

    MeasuredOpenings all;
    for (const MeasuredOpenings& measured : ofMeeting)
    {
        all.Openings.insert(all.Openings.end(), measured.Openings.begin(), measured.Openings.end());
        all.GapsLeftOut += measured.GapsLeftOut;
    }
    return all;
}
