#include <spatial/acoustic/AcousticZoneFile.h>

#include <core/serialization/HashedChunkFile.h>
#include <core/serialization/Serialize.h>
#include <math/IsFinite.h>
#include <math/MathSchemas.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
#include <utility>

namespace
{
    constexpr std::uint32_t kChunkCells = MakeFourCC('C', 'E', 'L', 'L');
    constexpr std::uint32_t kChunkNodes = MakeFourCC('N', 'O', 'D', 'E');
    constexpr std::uint32_t kChunkOpenings = MakeFourCC('O', 'P', 'E', 'N');
    constexpr std::uint32_t kChunkSurfaces = MakeFourCC('S', 'U', 'R', 'F');
    constexpr std::uint32_t kChunkHash = MakeFourCC('H', 'A', 'S', 'H');

    // Bounds on counts read from disk, so a wrongly written file cannot demand a huge allocation.
    constexpr std::uint32_t kMaxRecords = 1u << 24u;
    constexpr std::uint32_t kMaxNameLength = 1024;
    constexpr std::uint32_t kMaxNames = std::numeric_limits<std::uint8_t>::max() + 1u;
    // A cube's corner is counted in steps, in 32 bits.
    constexpr std::uint32_t kMaxLevels = 30;

    // Written as their own bytes, so neither may hold any that belong to no field.
    static_assert(sizeof(AcousticAirPoint) == 4 * sizeof(float));
    static_assert(sizeof(Triangle3d) == 9 * sizeof(float));

    bool WriteNode(BinaryWriter& writer, const AcousticNode& node)
    {
        return Serialize(writer, node.Centre) && Serialize(writer, node.Bounds);
    }

    bool ReadNode(BinaryReader& reader, AcousticNode& node)
    {
        return Deserialize(reader, node.Centre) && Deserialize(reader, node.Bounds);
    }

    bool WriteOpening(BinaryWriter& writer, const AcousticOpening& opening)
    {
        const ApertureFrame& frame = opening.Frame;
        return Serialize(writer, opening.NodeA) && Serialize(writer, opening.NodeB) && Serialize(writer, frame.Origin)
            && Serialize(writer, frame.Normal) && Serialize(writer, frame.Right) && Serialize(writer, frame.Up)
            && Serialize(writer, frame.HalfExtents) && Serialize(writer, opening.Area) && Serialize(writer, opening.Depth);
    }

    bool ReadOpening(BinaryReader& reader, AcousticOpening& opening)
    {
        ApertureFrame& frame = opening.Frame;
        return Deserialize(reader, opening.NodeA) && Deserialize(reader, opening.NodeB)
            && Deserialize(reader, frame.Origin) && Deserialize(reader, frame.Normal) && Deserialize(reader, frame.Right)
            && Deserialize(reader, frame.Up) && Deserialize(reader, frame.HalfExtents)
            && Deserialize(reader, opening.Area) && Deserialize(reader, opening.Depth);
    }

    bool WriteCells(BinaryWriter& writer, const AcousticCells& cells)
    {
        return Serialize(writer, cells.Lattice.Zone) && Serialize(writer, cells.Lattice.Step)
            && Serialize(writer, cells.Lattice.Levels) && SerializeTrivialArray(writer, cells.Cells)
            && SerializeTrivialArray(writer, cells.FirstAirPoint) && SerializeTrivialArray(writer, cells.AirPoints);
    }

    bool ReadCells(BinaryReader& reader, AcousticCells& cells)
    {
        return Deserialize(reader, cells.Lattice.Zone) && Deserialize(reader, cells.Lattice.Step)
            && Deserialize(reader, cells.Lattice.Levels) && DeserializeTrivialArray(reader, cells.Cells, kMaxRecords)
            && DeserializeTrivialArray(reader, cells.FirstAirPoint, kMaxRecords)
            && DeserializeTrivialArray(reader, cells.AirPoints, kMaxRecords);
    }

    bool WriteSurfaces(BinaryWriter& writer, const AcousticZoneFile& file)
    {
        const std::span<const Triangle3d> triangles = file.Zone.Surfaces.Triangles();
        return SerializeArray<std::string>(writer, file.SurfaceNames, Serialize)
            && SerializeTrivialArray(writer, file.Zone.SurfaceMaterials)
            && SerializeTrivialArray(writer, std::vector<Triangle3d>(triangles.begin(), triangles.end()));
    }

    bool ReadName(BinaryReader& reader, std::string& name) { return Deserialize(reader, name, kMaxNameLength); }

    // What the file holds before the triangles have a tree over them.
    struct ReadAcoustics
    {
        AcousticZoneFile File;
        std::vector<Triangle3d> Triangles;
    };

    // Unknown chunks are skipped.
    bool ReadAcousticChunk(std::uint32_t id, BinaryReader& reader, ReadAcoustics& read)
    {
        AcousticZone& zone = read.File.Zone;
        switch (id)
        {
        case kChunkCells:
            return ReadCells(reader, zone.Cells);
        case kChunkNodes:
            return DeserializeArray(reader, zone.Nodes, ReadNode, kMaxRecords);
        case kChunkOpenings:
            return DeserializeArray(reader, zone.Openings, ReadOpening, kMaxRecords);
        case kChunkSurfaces:
            return DeserializeArray(reader, read.File.SurfaceNames, ReadName, kMaxNames)
                && DeserializeTrivialArray(reader, zone.SurfaceMaterials, kMaxRecords)
                && DeserializeTrivialArray(reader, read.Triangles, kMaxRecords);
        default:
            return true;
        }
    }

    bool IsBox(const Aabb3d& box) { return IsFinite(box.Min) && IsFinite(box.Max) && box.IsValid(); }

    bool IsSize(float value) { return std::isfinite(value) && value >= 0.0f; }

    // Past this the arithmetic of a walk down the cells could overflow.
    bool IsNearEnoughToWalk(const Aabb3d& zone)
    {
        constexpr float kFarthest = 1.0e9f;  // metres
        const Aabb3d within = Aabb3d::FromMinMax(Vec3d(-kFarthest, -kFarthest, -kFarthest),
                                                 Vec3d(kFarthest, kFarthest, kFarthest));
        return within.Contains(zone.Min) && within.Contains(zone.Max);
    }

    // Whether every position in the zone comes to a step of the lattice.
    bool LatticeCoversZone(const AcousticLattice& lattice)
    {
        constexpr double kRounding = 1.001;
        if (!IsBox(lattice.Zone) || !IsNearEnoughToWalk(lattice.Zone) || !std::isfinite(lattice.Step)
            || lattice.Step <= 0.0f || lattice.Levels > kMaxLevels)
            return false;
        const double steps = std::ldexp(kRounding, static_cast<int>(lattice.Levels));
        const Vec3dd size = lattice.Zone.Max.As<double>() - lattice.Zone.Min.As<double>();
        return std::max({ size.X, size.Y, size.Z }) <= steps * static_cast<double>(lattice.Step);
    }

    // Whether the cells are one tree: each but the first the child of one before it, none halved further
    // than the lattice goes. A walk down it then always ends.
    bool CellsAreOneTree(const AcousticCells& cells)
    {
        constexpr std::uint32_t kChildren = 8;
        constexpr std::uint32_t kNoParent = UINT32_MAX;
        std::vector<std::uint32_t> levelOf(cells.Cells.size(), kNoParent);
        if (levelOf.empty())
            return false;
        levelOf.front() = cells.Lattice.Levels;
        for (std::uint32_t i = 0; i < cells.Cells.size(); ++i)
        {
            if (levelOf[i] == kNoParent)
                return false;
            if (cells.Cells[i].Kind() != AcousticCellKind::Divided)
                continue;
            const std::uint32_t first = cells.Cells[i].Value();
            if (levelOf[i] == 0 || first <= i || first + kChildren > cells.Cells.size() || levelOf[first] != kNoParent
                || levelOf[first + kChildren - 1] != kNoParent)
                return false;
            std::fill_n(levelOf.begin() + first, kChildren, levelOf[i] - 1);
        }
        return true;
    }

    bool CellsNameWhatExists(const AcousticCells& cells, std::size_t nodeCount)
    {
        const std::vector<std::uint32_t>& first = cells.FirstAirPoint;
        if (first.empty() || first.front() != 0 || first.back() != cells.AirPoints.size() || !std::ranges::is_sorted(first))
            return false;
        const bool pointsExist = std::ranges::all_of(cells.AirPoints, [&](const AcousticAirPoint& point)
                                                     { return point.Node < nodeCount && IsFinite(point.Position); });
        return pointsExist && std::ranges::all_of(cells.Cells, [&](const AcousticCell& cell)
        {
            switch (cell.Kind())
            {
            case AcousticCellKind::Clear: return cell.Value() < nodeCount;
            case AcousticCellKind::Touched: return cell.Value() + 1 < first.size();
            case AcousticCellKind::Closed:
            case AcousticCellKind::Divided: break;
            }
            return true;
        });
    }

    bool OpeningIsSound(const AcousticOpening& opening, std::size_t nodeCount)
    {
        const ApertureFrame& frame = opening.Frame;
        return opening.NodeA < nodeCount && opening.NodeB < nodeCount && opening.NodeA != opening.NodeB
            && IsFinite(frame.Origin) && IsFinite(frame.Normal) && IsFinite(frame.Right) && IsFinite(frame.Up)
            && IsSize(frame.HalfExtents.X) && IsSize(frame.HalfExtents.Y) && IsSize(opening.Area) && IsSize(opening.Depth);
    }

    bool SurfacesAreSound(const ReadAcoustics& read)
    {
        const std::vector<std::string>& names = read.File.SurfaceNames;
        const std::vector<std::uint8_t>& materials = read.File.Zone.SurfaceMaterials;
        return !names.empty() && names.front().empty() && materials.size() <= read.Triangles.size()
            && std::ranges::all_of(materials, [&](std::uint8_t material) { return material < names.size(); })
            && std::ranges::all_of(read.Triangles, [](const Triangle3d& triangle)
                                   { return IsFinite(triangle.V0) && IsFinite(triangle.V1) && IsFinite(triangle.V2); });
    }

    // Empty when what was read can be used, else what is wrong with it.
    std::string_view WhatIsWrong(const ReadAcoustics& read)
    {
        const AcousticZone& zone = read.File.Zone;
        if (!LatticeCoversZone(zone.Cells.Lattice))
            return "has a lattice that does not cover its zone";
        if (!CellsAreOneTree(zone.Cells))
            return "has cells that are not one tree";
        if (zone.Nodes.size() > kMaxAcousticNodes)
            return "has more nodes than a zone may";
        if (!CellsNameWhatExists(zone.Cells, zone.Nodes.size()))
            return "has a cell that names a node or an air point it does not hold";
        if (!std::ranges::all_of(zone.Nodes, [](const AcousticNode& node) { return IsFinite(node.Centre) && IsBox(node.Bounds); }))
            return "has a node with no place";
        if (!std::ranges::all_of(zone.Openings, [&](const AcousticOpening& opening) { return OpeningIsSound(opening, zone.Nodes.size()); }))
            return "has an opening that joins no two of its nodes, or has no place";
        if (!SurfacesAreSound(read))
            return "has a surface with no place, or of a kind it does not name";
        return {};
    }
}

std::vector<std::byte> EncodeAcousticZoneFile(const AcousticZoneFile& file)
{
    HashedChunkFileWriter out(kAcousticFileMagic, kAcousticFormatVersion);
    BinaryWriter& writer = out.Writer();
    const AcousticZone& zone = file.Zone;
    const bool written = out.Chunk(kChunkCells, 1, [&] { return WriteCells(writer, zone.Cells); })
        && out.Chunk(kChunkNodes, 1, [&] { return SerializeArray(writer, zone.Nodes, WriteNode); })
        && out.Chunk(kChunkOpenings, 1, [&] { return SerializeArray(writer, zone.Openings, WriteOpening); })
        && out.Chunk(kChunkSurfaces, 1, [&] { return WriteSurfaces(writer, file); });
    return written ? out.Finish(kChunkHash) : std::vector<std::byte>{};
}

bool DecodeAcousticZoneFile(std::span<const std::byte> bytes, AcousticZoneFile& file, std::string* error)
{
    file = AcousticZoneFile{};
    const HashedChunkFileFormat format{ .Magic = kAcousticFileMagic,
                                        .OldestVersion = kAcousticFormatVersion,
                                        .NewestVersion = kAcousticFormatVersion,
                                        .HashChunk = kChunkHash,
                                        .Subject = "acoustics file",
                                        .VersionAdvice = "is not this build's (recook the zone)" };
    ReadAcoustics read;
    const auto readChunk = [&](const ChunkHeader& chunk, BinaryReader& reader)
    { return ReadAcousticChunk(chunk.Id, reader, read); };
    if (ReadHashedChunkFile(bytes, format, readChunk, error) != HashedChunkFileRead::Read)
        return false;
    if (const std::string_view wrong = WhatIsWrong(read); !wrong.empty())
    {
        if (error != nullptr)
            *error = "acoustics file " + std::string(wrong);
        return false;
    }
    read.File.Zone.OwnSurfaceCount = static_cast<std::uint32_t>(read.File.Zone.SurfaceMaterials.size());
    read.File.Zone.Surfaces.Build(std::move(read.Triangles));
    file = std::move(read.File);
    return true;
}
