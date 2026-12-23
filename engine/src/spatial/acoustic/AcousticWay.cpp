#include <spatial/acoustic/AcousticWay.h>

#include <core/containers/UnionFind.h>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace
{
// Metres off a dock's plane where a zone's air is looked for: its bounds may stop short of the dock.
constexpr float kBesideDock[] = { 0.1f, 0.4f, 1.0f };

void SortByNode(AcousticWays& ways)
{
    std::ranges::stable_sort(ways, {}, [](const AcousticWay& way) { return std::tuple(way.From, way.ToZone); });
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
        { return static_cast<std::uint32_t>(std::clamp(metres / spacing, 1.0f, static_cast<float>(most))); };
        Columns = along(size.X, kMaxDockSamples);
        Rows = along(size.Y, kMaxDockSamples / Columns);
        Cell = Vec2d(size.X / static_cast<float>(Columns), size.Y / static_cast<float>(Rows));
    }

    [[nodiscard]] std::uint32_t Count() const { return Columns * Rows; }

    // The rectangle of the cells from `first` to `last`, both included.
    [[nodiscard]] ApertureFrame FrameOf(const ApertureFrame& dock, const Vec2i& first, const Vec2i& last) const
    {
        const Vec2d low(static_cast<float>(first.X) * Cell.X, static_cast<float>(first.Y) * Cell.Y);
        const Vec2d high(static_cast<float>(last.X + 1) * Cell.X, static_cast<float>(last.Y + 1) * Cell.Y);
        ApertureFrame frame = dock;
        const Vec2d middle = (low + high) * 0.5f - dock.HalfExtents;
        frame.Origin = AperturePoint(dock, middle);
        frame.HalfExtents = (high - low) * 0.5f;
        return frame;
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

struct Part
{
    Vec2i First{ INT32_MAX, INT32_MAX };
    Vec2i Last{ -1, -1 };
    std::uint32_t Cells = 0;
};

// The connected parts of like meetings, each at the index of its first cell and the rest empty.
std::vector<Part> ConnectedParts(const DockGrid& grid, const std::vector<Meeting>& meetings)
{
    UnionFind sets(meetings.size());
    for (std::uint32_t i = 0; i < meetings.size(); ++i)
    {
        if (i % grid.Columns != 0 && meetings[i] == meetings[i - 1])
            sets.Join(i, i - 1);
        if (i >= grid.Columns && meetings[i] == meetings[i - grid.Columns])
            sets.Join(i, i - grid.Columns);
    }
    std::vector<Part> parts(meetings.size());
    for (std::uint32_t i = 0; i < meetings.size(); ++i)
    {
        if (!meetings[i].IsOpen())
            continue;
        const Vec2i at(static_cast<int>(i % grid.Columns), static_cast<int>(i / grid.Columns));
        Part& part = parts[sets.Find(i)];
        part.First = Vec2i(std::min(part.First.X, at.X), std::min(part.First.Y, at.Y));
        part.Last = Vec2i(std::max(part.Last.X, at.X), std::max(part.Last.Y, at.Y));
        ++part.Cells;
    }
    return parts;
}
} // namespace

std::span<const AcousticWay> WaysFrom(const AcousticWays& ways, std::uint32_t node)
{
    return std::ranges::equal_range(ways, node, {}, &AcousticWay::From);
}

AcousticWays WaysWithin(ZoneId id, const AcousticZone& zone)
{
    AcousticWays ways;
    ways.reserve(zone.Openings.size() * 2);
    for (const AcousticOpening& opening : zone.Openings)
    {
        ways.push_back({ opening.NodeA, id, opening.NodeB, opening.Frame, opening.Area });
        ways.push_back({ opening.NodeB, id, opening.NodeA, ApertureFromBehind(opening.Frame), opening.Area });
    }
    SortByNode(ways);
    return ways;
}

void JoinAcrossDock(const ApertureFrame& dock, const AcousticZoneSide& here, const AcousticZoneSide& there)
{
    const DockGrid grid(dock.HalfExtents);
    std::vector<Meeting> meetings(grid.Count());
    for (std::uint32_t i = 0; i < meetings.size(); ++i)
    {
        const Vec2i at(static_cast<int>(i % grid.Columns), static_cast<int>(i / grid.Columns));
        meetings[i] = MeetingAt(grid.FrameOf(dock, at, at).Origin, dock.Normal, here.Zone, there.Zone);
    }
    const std::vector<Part> parts = ConnectedParts(grid, meetings);
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (parts[i].Cells == 0)
            continue;
        const ApertureFrame frame = grid.FrameOf(dock, parts[i].First, parts[i].Last);
        const float area = static_cast<float>(parts[i].Cells) * grid.Cell.X * grid.Cell.Y;
        here.Joins.push_back({ meetings[i].Near, there.Id, meetings[i].Far, frame, area });
        there.Joins.push_back({ meetings[i].Far, here.Id, meetings[i].Near, ApertureFromBehind(frame), area });
    }
    SortByNode(here.Joins);
    SortByNode(there.Joins);
}
