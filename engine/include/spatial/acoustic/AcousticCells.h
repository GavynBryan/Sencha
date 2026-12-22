#pragma once

#include <math/Vec.h>
#include <math/geometry/3d/Aabb3d.h>

#include <cstdint>
#include <span>
#include <vector>

inline constexpr std::uint32_t kNoAcousticNode = UINT32_MAX;

// A cube of space on the lattice: 2^Level steps along each side, its low corner at X, Y, Z steps.
struct AcousticCube
{
    std::uint32_t X = 0;
    std::uint32_t Y = 0;
    std::uint32_t Z = 0;
    std::uint32_t Level = 0;

    // `index` below 8: bit 0 is the far half along x, bit 1 along y, bit 2 along z.
    [[nodiscard]] AcousticCube Child(std::uint32_t index) const;
};

// One cube around a zone, halved again and again. Corners are whole steps from
// Zone.Min, so neighbours agree on the face they share.
struct AcousticLattice
{
    Aabb3d Zone;
    float Step = 1.0f;         // metres
    std::uint32_t Levels = 0;  // the whole cube is 2^Levels steps wide

    [[nodiscard]] AcousticCube Whole() const { return AcousticCube{ .Level = Levels }; }
    [[nodiscard]] bool MeetsZone(const AcousticCube& cube) const;
    // The part of the cube inside the zone.
    [[nodiscard]] Aabb3d BoundsOf(const AcousticCube& cube) const;
    // `cube`'s bounds moved out by half a step, or half way to the zone's end where that is nearer:
    // each face lies in the cells beyond it.
    [[nodiscard]] Aabb3d ReachPast(const AcousticCube& cube) const;
    // The point of a clear cell nearest `position`, kept just off the cell's faces, where a surface may lie.
    [[nodiscard]] Vec3d NearestAirIn(const AcousticCube& clear, const Vec3d& position) const;
};

enum class AcousticCellKind : std::uint8_t
{
    Closed,   // inside something solid, or outside the zone
    Clear,    // air with no surface in it; Value is its node
    Touched,  // a surface passes through; Value picks its air points
    Divided,  // Value is the first of its eight children
};

class AcousticCell
{
public:
    static constexpr std::uint32_t kMaxValue = (1u << 30u) - 1u;

    AcousticCell() = default;
    AcousticCell(AcousticCellKind kind, std::uint32_t value)
        : Packed((static_cast<std::uint32_t>(kind) << 30u) | (value & kMaxValue)) {}

    [[nodiscard]] AcousticCellKind Kind() const { return static_cast<AcousticCellKind>(Packed >> 30u); }
    [[nodiscard]] std::uint32_t Value() const { return Packed & kMaxValue; }

    friend bool operator==(const AcousticCell&, const AcousticCell&) = default;

private:
    std::uint32_t Packed = 0;
};

// A place in the air known to be in a node.
struct AcousticAirPoint
{
    Vec3d Position;
    std::uint32_t Node = kNoAcousticNode;

    friend bool operator==(const AcousticAirPoint&, const AcousticAirPoint&) = default;
};

struct AcousticCellPlace
{
    std::uint32_t Index = 0;  // into AcousticCells::Cells
    AcousticCell Cell;
    AcousticCube Cube;
};

// Which node each part of a zone's air belongs to: large cells in open air, small ones where
// surfaces are. A clear cell answers alone. A surface can part a touched cell between nodes, so it
// answers with points in the air near it, and the one a position can see decides.
struct AcousticCells
{
    AcousticLattice Lattice;
    std::vector<AcousticCell> Cells;            // the first is the whole lattice
    std::vector<std::uint32_t> FirstAirPoint;   // per touched cell, and one past the last
    std::vector<AcousticAirPoint> AirPoints;

    // Closed for a position outside the zone.
    [[nodiscard]] AcousticCellPlace Find(const Vec3d& position) const;

    // The air points of a touched cell; none for any other.
    [[nodiscard]] std::span<const AcousticAirPoint> AirPointsOf(const AcousticCell& cell) const;

    // Calls visit(air point) for the air of the cell at `position`, then for the nearest air in each
    // of the cells around it: the nodes the position could be in. One point can come twice.
    template <typename Visit>
    void VisitAirNear(const Vec3d& position, const Visit& visit) const;
};

template <typename Visit>
void AcousticCells::VisitAirNear(const Vec3d& position, const Visit& visit) const
{
    const Aabb3d past = Lattice.ReachPast(Find(position).Cube);
    const float x[] = { position.X, past.Min.X, past.Max.X };
    const float y[] = { position.Y, past.Min.Y, past.Max.Y };
    const float z[] = { position.Z, past.Min.Z, past.Max.Z };
    constexpr std::uint32_t kHereAndAround = 27;
    for (std::uint32_t i = 0; i < kHereAndAround; ++i)
    {
        const AcousticCellPlace place = Find(Vec3d(x[i % 3], y[(i / 3) % 3], z[i / 9]));
        if (place.Cell.Kind() == AcousticCellKind::Clear)
            visit(AcousticAirPoint{ Lattice.NearestAirIn(place.Cube, position), place.Cell.Value() });
        for (const AcousticAirPoint& point : AirPointsOf(place.Cell))
            visit(point);
    }
}
