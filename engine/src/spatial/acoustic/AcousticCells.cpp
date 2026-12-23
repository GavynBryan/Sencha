#include <spatial/acoustic/AcousticCells.h>

#include <math/geometry/3d/AabbDistance.h>

#include <algorithm>

AcousticCube AcousticCube::Child(std::uint32_t index) const
{
    const std::uint32_t half = 1u << (Level - 1);
    return AcousticCube{ .X = X + (index & 1u) * half,
                         .Y = Y + ((index >> 1u) & 1u) * half,
                         .Z = Z + ((index >> 2u) & 1u) * half,
                         .Level = Level - 1 };
}

bool AcousticLattice::MeetsZone(const AcousticCube& cube) const
{
    const Vec3d corner(static_cast<float>(cube.X), static_cast<float>(cube.Y), static_cast<float>(cube.Z));
    const Vec3d low = Zone.Min + corner * Step;
    return low.X < Zone.Max.X && low.Y < Zone.Max.Y && low.Z < Zone.Max.Z;
}

Aabb3d AcousticLattice::BoundsOf(const AcousticCube& cube) const
{
    const Vec3d low(static_cast<float>(cube.X), static_cast<float>(cube.Y), static_cast<float>(cube.Z));
    const float width = static_cast<float>(1u << cube.Level);
    const Vec3d high = low + Vec3d(width, width, width);
    return Aabb3d(NearestPointInBounds(Zone.Min + low * Step, Zone), NearestPointInBounds(Zone.Min + high * Step, Zone));
}

Aabb3d AcousticLattice::ReachPast(const AcousticCube& cube) const
{
    const Aabb3d bounds = BoundsOf(cube);
    const Vec3d step(Step, Step, Step);
    const Vec3d low = bounds.Min - step * 0.5f;
    const Vec3d high = (bounds.Max + NearestPointInBounds(bounds.Max + step, Zone)) * 0.5f;
    return Aabb3d(low, high);
}

Vec3d AcousticLattice::NearestAirIn(const AcousticCube& clear, const Vec3d& position) const
{
    const Aabb3d bounds = BoundsOf(clear);
    const Vec3d size = bounds.Size();
    const float most = Step * 0.01f;
    const Vec3d inset(std::min(size.X * 0.25f, most), std::min(size.Y * 0.25f, most), std::min(size.Z * 0.25f, most));
    return NearestPointInBounds(position, Aabb3d(bounds.Min + inset, bounds.Max - inset));
}

AcousticCellPlace AcousticCells::Find(const Vec3d& position) const
{
    AcousticCellPlace place;
    place.Cube = Lattice.Whole();
    if (Cells.empty() || !Lattice.Zone.Contains(position))
        return place;

    const Vec3d steps = (position - Lattice.Zone.Min) / Lattice.Step;
    const std::uint32_t last = (1u << Lattice.Levels) - 1u;
    const std::uint32_t x = std::min(static_cast<std::uint32_t>(steps.X), last);
    const std::uint32_t y = std::min(static_cast<std::uint32_t>(steps.Y), last);
    const std::uint32_t z = std::min(static_cast<std::uint32_t>(steps.Z), last);

    place.Cell = Cells.front();
    while (place.Cell.Kind() == AcousticCellKind::Divided)
    {
        const std::uint32_t bit = place.Cube.Level - 1;
        const std::uint32_t child = ((x >> bit) & 1u) | (((y >> bit) & 1u) << 1u) | (((z >> bit) & 1u) << 2u);
        place.Cube = place.Cube.Child(child);
        place.Index = place.Cell.Value() + child;
        place.Cell = Cells[place.Index];
    }
    return place;
}

std::span<const AcousticAirPoint> AcousticCells::AirPointsOf(const AcousticCell& cell) const
{
    if (cell.Kind() != AcousticCellKind::Touched)
        return {};
    const std::uint32_t first = FirstAirPoint[cell.Value()];
    return std::span(AirPoints).subspan(first, FirstAirPoint[cell.Value() + 1] - first);
}
