#include <spatial/acoustic/AcousticWay.h>

#include <core/containers/UnionFind.h>
#include <math/geometry/3d/RigidMapping.h>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace
{
// Metres off an opening's plane where a zone's air is looked for: its bounds may stop short of a dock.
constexpr float kBesideDock[] = { 0.1f, 0.4f, 1.0f };

void SortByNode(AcousticWays& ways)
{
    std::ranges::stable_sort(ways, {}, [](const AcousticWay& way) { return std::tuple(way.From, way.ToZone, way.Opening); });
}

AcousticAirPoint AirBeside(const AcousticZone& zone, const Vec3d& onDock, const Vec3d& away)
{
    for (const float metres : kBesideDock)
    {
        const Vec3d position = onDock + away * metres;
        if (const std::uint32_t node = FindAcousticNode(zone, position); node != kNoAcousticNode)
            return { position, node };
    }
    return {};
}

// Adds `there`, which leads out of `from`, and the way back.
void AddBothWays(const AcousticWay& there, ZoneId from, AcousticWays& ways, AcousticWays& waysBack)
{
    AcousticWay back = there;
    back.From = there.To;
    back.ToZone = from;
    back.To = there.From;
    if (there.Mapping)
    {
        back.Frame = CarriedAperture(*there.Mapping, there.Frame);
        back.Mapping = InverseRigidMapping(*there.Mapping);
    }
    back.Frame = ApertureFromBehind(back.Frame);
    ways.push_back(there);
    waysBack.push_back(back);
}

struct CellRectangle
{
    std::uint32_t Column = 0;
    std::uint32_t Row = 0;
    std::uint32_t Columns = 1;
    std::uint32_t Rows = 1;
};

// A dock's rectangle in equal cells, each tested at its middle.
struct DockGrid
{
    std::uint32_t Columns = 1;
    std::uint32_t Rows = 1;
    Vec2d Cell;

    explicit DockGrid(const Vec2d& halfExtents)
    {
        const Vec2d size = halfExtents * 2.0f;
        const float spacing =
            std::max(kDockSampleSpacing, std::sqrt(size.X * size.Y / static_cast<float>(kMaxDockSamples)));
        const auto along = [spacing](float metres, std::uint32_t most)
        { return static_cast<std::uint32_t>(std::clamp(std::ceil(metres / spacing), 1.0f, static_cast<float>(most))); };
        Columns = along(size.X, kMaxDockSamples);
        Rows = along(size.Y, kMaxDockSamples / Columns);
        Cell = Vec2d(size.X / static_cast<float>(Columns), size.Y / static_cast<float>(Rows));
    }

    [[nodiscard]] std::uint32_t Count() const { return Columns * Rows; }

    [[nodiscard]] ApertureFrame FrameOf(const ApertureFrame& dock, const CellRectangle& cells) const
    {
        const Vec2d low(static_cast<float>(cells.Column) * Cell.X, static_cast<float>(cells.Row) * Cell.Y);
        ApertureFrame frame = dock;
        frame.HalfExtents = Vec2d(static_cast<float>(cells.Columns) * Cell.X, static_cast<float>(cells.Rows) * Cell.Y)
                          * 0.5f;
        frame.Origin = AperturePoint(dock, low + frame.HalfExtents - dock.HalfExtents);
        return frame;
    }

    [[nodiscard]] Vec3d MiddleOf(const ApertureFrame& dock, std::uint32_t cell) const
    {
        return FrameOf(dock, { cell % Columns, cell / Columns, 1, 1 }).Origin;
    }
};

// The nodes whose air meets at one cell of the grid.
struct Meeting
{
    std::uint32_t Near = kNoAcousticNode;
    std::uint32_t Far = kNoAcousticNode;

    [[nodiscard]] bool IsOpen() const { return Near != kNoAcousticNode; }
    friend bool operator==(const Meeting&, const Meeting&) = default;
};

Meeting MeetingAt(const Vec3d& onDock, const Vec3d& normal, const AcousticZone& here, const AcousticZone& there)
{
    const AcousticAirPoint before = AirBeside(here, onDock, -normal);
    const AcousticAirPoint beyond = AirBeside(there, onDock, normal);
    if (before.Node == kNoAcousticNode || beyond.Node == kNoAcousticNode
        || here.Surfaces.AirSegmentOccluded(before.Position, beyond.Position)
        || there.Surfaces.AirSegmentOccluded(before.Position, beyond.Position))
        return {};
    return { before.Node, beyond.Node };
}

// The node whose air reaches an aperture's plane from its front.
std::uint32_t NodeInFront(const AcousticZone& zone, const Vec3d& onAperture, const Vec3d& normal)
{
    constexpr float kOffPlane = 0.05f; // the plane can lie in the face of a wall
    const AcousticAirPoint air = AirBeside(zone, onAperture, normal);
    if (air.Node == kNoAcousticNode || zone.Surfaces.AirSegmentOccluded(air.Position, onAperture + normal * kOffPlane))
        return kNoAcousticNode;
    return air.Node;
}

constexpr std::uint32_t kNoPart = UINT32_MAX;

// For each cell, the connected part of like meetings it is in, named by one of its cells.
std::vector<std::uint32_t> PartOfEachCell(const DockGrid& grid, const std::vector<Meeting>& meetings)
{
    UnionFind sets(meetings.size());
    for (std::uint32_t i = 0; i < meetings.size(); ++i)
    {
        if (i % grid.Columns != 0 && meetings[i] == meetings[i - 1])
            sets.Join(i, i - 1);
        if (i >= grid.Columns && meetings[i] == meetings[i - grid.Columns])
            sets.Join(i, i - grid.Columns);
    }
    std::vector<std::uint32_t> parts(meetings.size(), kNoPart);
    for (std::uint32_t i = 0; i < meetings.size(); ++i)
        if (meetings[i].IsOpen())
            parts[i] = sets.Find(i);
    return parts;
}

// Takes out of `parts` a rectangle of one part's cells that starts at `first`: as long as it goes, then as high.
CellRectangle TakeRectangle(const DockGrid& grid, std::vector<std::uint32_t>& parts, std::uint32_t first)
{
    const std::uint32_t part = parts[first];
    CellRectangle taken{ .Column = first % grid.Columns, .Row = first / grid.Columns };
    while (taken.Column + taken.Columns < grid.Columns && parts[first + taken.Columns] == part)
        ++taken.Columns;
    const auto row = [&](std::uint32_t up) { return std::span(parts).subspan(first + up * grid.Columns, taken.Columns); };
    const auto isPart = [part](std::uint32_t cell) { return cell == part; };
    while (taken.Row + taken.Rows < grid.Rows && std::ranges::all_of(row(taken.Rows), isPart))
        ++taken.Rows;
    for (std::uint32_t up = 0; up < taken.Rows; ++up)
        std::ranges::fill(row(up), kNoPart);
    return taken;
}

// Cuts `opening`, whose normal points out of `here`, into rectangles where `meetingAt` finds the same two nodes.
template <typename MeetingAtPlace>
void JoinWhereOpen(const ApertureFrame& opening, const std::optional<Transform3f>& mapping, const AcousticZoneSide& here,
                   const AcousticZoneSide& there, std::uint32_t& nextOpening, const MeetingAtPlace& meetingAt)
{
    const DockGrid grid(opening.HalfExtents);
    std::vector<Meeting> meetings(grid.Count());
    for (std::uint32_t i = 0; i < meetings.size(); ++i)
        meetings[i] = meetingAt(grid.MiddleOf(opening, i));

    std::vector<std::uint32_t> parts = PartOfEachCell(grid, meetings);
    std::vector<float> areas(grid.Count());
    for (const std::uint32_t part : parts)
        if (part != kNoPart)
            areas[part] += grid.Cell.X * grid.Cell.Y;

    for (std::uint32_t i = 0; i < parts.size(); ++i)
    {
        const std::uint32_t part = parts[i];
        if (part == kNoPart)
            continue;
        const auto [inHere, inThere] = meetings[i];
        const ApertureFrame frame = grid.FrameOf(opening, TakeRectangle(grid, parts, i));
        const AcousticWay across{ .From = inHere,
                                  .ToZone = there.Id,
                                  .To = inThere,
                                  .Opening = nextOpening + part,
                                  .Rectangle = nextOpening + i,
                                  .Frame = frame,
                                  .Area = areas[part],
                                  .Mapping = mapping };
        AddBothWays(across, here.Id, here.Joins, there.Joins);
    }
    nextOpening += grid.Count();
    SortByNode(here.Joins);
    SortByNode(there.Joins);
}
} // namespace

std::span<const AcousticWay> WaysFrom(const AcousticWays& ways, std::uint32_t node)
{
    return std::ranges::equal_range(ways, node, {}, &AcousticWay::From);
}

AcousticWays WaysWithin(ZoneId id, const AcousticZone& zone, std::uint32_t& nextRectangle)
{
    AcousticWays ways;
    ways.reserve(zone.Openings.size() * 2);
    for (std::uint32_t i = 0; i < zone.Openings.size(); ++i)
    {
        const AcousticOpening& opening = zone.Openings[i];
        const AcousticWay there{ .From = opening.NodeA,
                                 .ToZone = id,
                                 .To = opening.NodeB,
                                 .Opening = i,
                                 .Rectangle = nextRectangle++,
                                 .Frame = opening.Frame,
                                 .Area = opening.Area,
                                 .Depth = opening.Depth };
        AddBothWays(there, id, ways, ways);
    }
    SortByNode(ways);
    return ways;
}

bool AirMeetsAt(const Vec3d& place, const Vec3d& normal, const AcousticZone& here, const AcousticZone& there)
{
    return MeetingAt(place, normal, here, there).IsOpen();
}

void JoinAcrossDock(const ApertureFrame& dock, const AcousticZoneSide& here, const AcousticZoneSide& there,
                    std::uint32_t& nextOpening)
{
    // Always cut from the same side, so the joins do not depend on which zone came first.
    if (there.Id < here.Id)
        return JoinAcrossDock(ApertureFromBehind(dock), there, here, nextOpening);
    JoinWhereOpen(dock, {}, here, there, nextOpening,
                  [&](const Vec3d& onDock) { return MeetingAt(onDock, dock.Normal, here.Zone, there.Zone); });
}

void JoinAcrossLink(const ApertureFrame& inHere, const ApertureFrame& inThere, const AcousticZoneSide& here,
                    const AcousticZoneSide& there, std::uint32_t& nextOpening)
{
    const Transform3f mapping = ApertureMapping(inHere, inThere);
    const auto meeting = [&](const Vec3d& onAperture) -> Meeting {
        const std::uint32_t before = NodeInFront(here.Zone, onAperture, inHere.Normal);
        const std::uint32_t beyond = NodeInFront(there.Zone, mapping.TransformPoint(onAperture), inThere.Normal);
        return before != kNoAcousticNode && beyond != kNoAcousticNode ? Meeting{ before, beyond } : Meeting{};
    };
    JoinWhereOpen(ApertureFromBehind(inHere), mapping, here, there, nextOpening, meeting);
}
