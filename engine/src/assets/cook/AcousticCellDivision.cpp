#include "AcousticCellDivision.h"

#include <jobs/ForEachIndex.h>
#include <math/PositionSpacing.h>
#include <math/geometry/3d/AabbDistance.h>
#include <math/geometry/3d/OrthonormalBasis.h>
#include <math/geometry/3d/UnitOr.h>

#include <algorithm>
#include <array>
#include <numeric>
#include <optional>

namespace
{
    constexpr std::uint32_t kCellsPerJob = 32;
    constexpr std::uint32_t kChildren = 8;

    // Metres past a cell's faces within which a surface counts as in it, so one lying along a
    // shared face is in both. Far from the origin rounding moves a face by more than a millimetre.
    float ReachOfFaces(const Aabb3d& zone)
    {
        return std::max(1e-3f, std::max(PositionSpacing(zone.Min), PositionSpacing(zone.Max)) * 4.0f);
    }

    // A surface bent or stepped by less than this share of the smallest cell is flat.
    constexpr float kFlatShare = 0.5f;
    // The cosine between a flat surface and any triangle of it.
    constexpr float kFlatFacing = 0.9f;
    // The share of a cell's cross-section a surface covers to reach from side to side.
    constexpr float kCrossesCell = 0.98f;

    struct UndecidedCell
    {
        std::uint32_t Index = 0;
        std::vector<std::uint32_t> Surfaces;
    };

    std::vector<std::uint32_t> SurfacesMeeting(std::span<const Triangle3d> surfaces,
                                               std::span<const std::uint32_t> among, const Aabb3d& bounds)
    {
        std::vector<std::uint32_t> meeting;
        for (const std::uint32_t surface : among)
            if (TriangleMeetsBounds(surfaces[surface], bounds))
                meeting.push_back(surface);
        return meeting;
    }

    float SectionAreaOf(const Aabb3d& bounds, const Vec3d& on, const Vec3d& normal)
    {
        const auto [across, along] = OrthonormalBasisOf(normal);
        const float reach = bounds.Size().Magnitude() * 2.0f;
        const std::array<Vec3d, 4> sheet = { on + (across + along) * reach, on + (across - along) * reach,
                                             on - (across + along) * reach, on - (across - along) * reach };
        return AreaNormalOf(ClipConvexPolygon(sheet, bounds)).Magnitude();
    }

    struct Sheet
    {
        Vec3d Centre;
        Vec3d Normal;
    };

    // The surfaces as one flat sheet from side to side of the cell, if they are one.
    std::optional<Sheet> SheetAcross(std::span<const Triangle3d> surfaces, std::span<const std::uint32_t> among,
                                     const Aabb3d& bounds, float tolerance)
    {
        Vec3d areaNormal;
        Vec3d weightedCentre;
        float area = 0.0f;
        std::vector<Vec3d> corners;
        for (const std::uint32_t surface : among)
        {
            const Triangle3d& triangle = surfaces[surface];
            const std::array<Vec3d, 3> whole = { triangle.V0, triangle.V1, triangle.V2 };
            const std::vector<Vec3d> inside = ClipConvexPolygon(whole, bounds);
            if (inside.size() < 3)
                continue;
            const Vec3d normal = AreaNormalOf(inside);
            const float insideArea = normal.Magnitude();
            const Vec3d sum = std::accumulate(inside.begin(), inside.end(), Vec3d());
            areaNormal += normal;
            weightedCentre += sum * (insideArea / static_cast<float>(inside.size()));
            area += insideArea;
            corners.insert(corners.end(), inside.begin(), inside.end());
        }
        if (areaNormal.SqrMagnitude() <= 0.0f)
            return std::nullopt;
        const Sheet sheet{ weightedCentre / area, areaNormal.Normalized() };
        const bool flat = std::ranges::all_of(corners, [&](const Vec3d& corner)
                                              { return std::abs((corner - sheet.Centre).Dot(sheet.Normal)) <= tolerance; });
        if (!flat || area < kCrossesCell * SectionAreaOf(bounds, sheet.Centre, sheet.Normal))
            return std::nullopt;
        return sheet;
    }

    // Whether all the cell holds is one flat solid from side to side, or one face of it, so that
    // halving the cell would tell no more about the air. A wall or a floor, away from its edges.
    bool OneFlatSolidCrosses(std::span<const Triangle3d> surfaces, std::span<const std::uint32_t> among,
                             const Aabb3d& bounds, float tolerance)
    {
        const Vec3d facing = UnitOr(AreaNormalOf(surfaces[among.front()]), Vec3d::Up());
        std::vector<std::uint32_t> front;
        std::vector<std::uint32_t> back;
        for (const std::uint32_t surface : among)
        {
            const Vec3d normal = AreaNormalOf(surfaces[surface]);
            const float along = normal.Dot(facing);
            if (std::abs(along) < kFlatFacing * normal.Magnitude())
                return false;
            (along >= 0.0f ? front : back).push_back(surface);
        }
        const std::optional<Sheet> nearer = SheetAcross(surfaces, front, bounds, tolerance);
        if (!nearer || back.empty())
            return nearer.has_value();
        const std::optional<Sheet> farther = SheetAcross(surfaces, back, bounds, tolerance);
        return farther && (nearer->Centre - farther->Centre).Dot(nearer->Normal) > 0.0f;
    }

    AcousticLattice LatticeOver(const Aabb3d& zone, float step)
    {
        AcousticLattice lattice{ .Zone = zone, .Step = step };
        const Vec3d size = zone.Size();
        const float widest = std::max({ size.X, size.Y, size.Z });
        while (step * static_cast<float>(1u << lattice.Levels) < widest)
            ++lattice.Levels;
        return lattice;
    }

    AcousticCellKind KindOf(const UndecidedCell& cell, const AcousticCube& cube, const AcousticLattice& lattice,
                            std::span<const Triangle3d> surfaces, std::span<const ApertureFrame> partings)
    {
        if (!lattice.MeetsZone(cube))
            return AcousticCellKind::Closed;
        const bool isParted = cube.Level > 0 && std::ranges::any_of(partings, [&](const ApertureFrame& parting)
            { return BoxTouchesAperture(parting, lattice.BoundsOf(cube), 0.0f, 0.0f); });
        if (isParted)
            return AcousticCellKind::Divided;
        if (cell.Surfaces.empty())
            return AcousticCellKind::Clear;
        if (cube.Level == 0
            || OneFlatSolidCrosses(surfaces, cell.Surfaces, lattice.BoundsOf(cube), lattice.Step * kFlatShare))
            return AcousticCellKind::Touched;
        return AcousticCellKind::Divided;
    }
}

DividedCells DivideAroundSurfaces(std::span<const Triangle3d> surfaces, std::span<const ApertureFrame> partings,
                                  const Aabb3d& zone, float smallestCell, std::uint32_t maxCells, JobSystem* jobs)
{
    DividedCells divided;
    divided.SmallestCell = smallestCell;
    AcousticLattice& lattice = divided.Cells.Lattice;
    std::vector<AcousticCell>& cells = divided.Cells.Cells;
    std::vector<AcousticCube>& cubes = divided.Cubes;
    const float onFace = ReachOfFaces(zone);
    lattice = LatticeOver(zone, smallestCell);
    cells.emplace_back();
    cubes.push_back(lattice.Whole());
    divided.SurfacesIn.emplace_back();

    std::vector<std::uint32_t> all(surfaces.size());
    std::iota(all.begin(), all.end(), 0u);
    std::vector<UndecidedCell> undecided(1);
    undecided.front().Surfaces = SurfacesMeeting(surfaces, all, GrownBy(zone, onFace));

    // Every undecided cell is the same size, and each round halves it.
    while (!undecided.empty())
    {
        const auto count = static_cast<std::uint32_t>(undecided.size());
        std::vector<AcousticCellKind> kinds(count);
        ForEachIndex(jobs, count, kCellsPerJob, [&](std::uint32_t i)
                     { kinds[i] = KindOf(undecided[i], cubes[undecided[i].Index], lattice, surfaces, partings); });

        const auto toDivide = static_cast<std::uint64_t>(std::ranges::count(kinds, AcousticCellKind::Divided));
        if (toDivide > 0 && cells.size() + toDivide * kChildren > maxCells)
        {
            std::ranges::replace(kinds, AcousticCellKind::Divided, AcousticCellKind::Touched);
            divided.SmallestCell = lattice.Step * static_cast<float>(1u << cubes.back().Level);
        }

        std::vector<std::uint32_t> parents;
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const std::uint32_t index = undecided[i].Index;
            const bool divides = kinds[i] == AcousticCellKind::Divided;
            cells[index] = AcousticCell(kinds[i], divides ? static_cast<std::uint32_t>(cells.size()) : 0u);
            if (kinds[i] == AcousticCellKind::Touched)
                divided.SurfacesIn[index] = std::move(undecided[i].Surfaces);
            if (!divides)
                continue;
            parents.push_back(i);
            cells.resize(cells.size() + kChildren);
            divided.SurfacesIn.resize(cells.size());
            for (std::uint32_t child = 0; child < kChildren; ++child)
                cubes.push_back(cubes[index].Child(child));
        }

        std::vector<UndecidedCell> children(parents.size() * kChildren);
        ForEachIndex(jobs, static_cast<std::uint32_t>(children.size()), kCellsPerJob, [&](std::uint32_t i)
        {
            const UndecidedCell& parent = undecided[parents[i / kChildren]];
            const std::uint32_t index = cells[parent.Index].Value() + i % kChildren;
            children[i] = { index, SurfacesMeeting(surfaces, parent.Surfaces,
                                                   GrownBy(lattice.BoundsOf(cubes[index]), onFace)) };
        });
        undecided = std::move(children);
    }
    return divided;
}
