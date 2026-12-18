#include <assets/static_mesh/MeshLoader.h>

#include <assets/static_mesh/StaticMeshFormat.h>
#include <core/serialization/BinaryReader.h>
#include <assets/static_mesh/MeshValidation.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <fstream>
#include <istream>
#include <utility>
#include <vector>

namespace
{
    class MemoryStreamBuffer final : public std::streambuf
    {
    public:
        explicit MemoryStreamBuffer(std::span<const std::byte> bytes)
        {
            char* begin = &Empty;
            char* end = begin;
            if (!bytes.empty())
            {
                begin = reinterpret_cast<char*>(const_cast<std::byte*>(bytes.data()));
                end = begin + bytes.size();
            }

            setg(begin, begin, end);
        }

    protected:
        std::streambuf* setbuf(char_type*, std::streamsize) override
        {
            return this;
        }

        std::streamsize xsgetn(char_type* destination, std::streamsize count) override
        {
            const std::streamsize available = egptr() - gptr();
            const std::streamsize toRead = std::min(count, available);
            if (toRead > 0)
            {
                std::memcpy(destination, gptr(), static_cast<size_t>(toRead));
                gbump(static_cast<int>(toRead));
            }
            return toRead;
        }

        pos_type seekoff(off_type offset,
                         std::ios_base::seekdir direction,
                         std::ios_base::openmode which) override
        {
            if ((which & std::ios_base::in) == 0)
                return pos_type(off_type(-1));

            const off_type size = egptr() - eback();
            off_type next = 0;
            switch (direction)
            {
            case std::ios_base::beg:
                next = offset;
                break;
            case std::ios_base::cur:
                next = (gptr() - eback()) + offset;
                break;
            case std::ios_base::end:
                next = size + offset;
                break;
            default:
                return pos_type(off_type(-1));
            }

            if (next < 0 || next > size)
                return pos_type(off_type(-1));

            setg(eback(), eback() + next, egptr());
            return pos_type(next);
        }

        pos_type seekpos(pos_type position, std::ios_base::openmode which) override
        {
            return seekoff(off_type(position), std::ios_base::beg, which);
        }

    private:
        char Empty = '\0';
    };

    struct ByteRegion
    {
        uint64_t Offset = 0;
        uint64_t Size = 0;

        [[nodiscard]] uint64_t End() const
        {
            return Offset + Size;
        }
    };

    Aabb3d ReadBounds(const float (&minValue)[3], const float (&maxValue)[3])
    {
        return Aabb3d::FromMinMax(
            Vec3d(minValue[0], minValue[1], minValue[2]),
            Vec3d(maxValue[0], maxValue[1], maxValue[2]));
    }

    template <typename T>
    bool ReadObjectAt(BinaryReader& reader, size_t offset, T& out)
    {
        std::istream& stream = reader.GetStream();
        stream.clear();
        stream.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        if (!stream.good())
            return false;

        return reader.Read(out);
    }

    template <typename T>
    bool ReadArrayAt(BinaryReader& reader, size_t offset, size_t count, std::vector<T>& out)
    {
        std::istream& stream = reader.GetStream();
        stream.clear();
        stream.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        if (!stream.good())
            return false;

        out.resize(count);
        if (count == 0)
            return true;

        return reader.ReadBytes(
            reinterpret_cast<char*>(out.data()),
            static_cast<std::streamsize>(sizeof(T) * count));
    }

    bool IsRegionWithinFile(const ByteRegion& region, size_t fileSize)
    {
        return region.End() >= region.Offset && region.End() <= fileSize;
    }

    bool RegionsOverlap(const ByteRegion& a, const ByteRegion& b)
    {
        return a.Offset < b.End() && b.Offset < a.End();
    }

bool Fail(std::string* error, std::string reason)
{
    if (error != nullptr)
        *error = std::move(reason);
    return false;
}

// `outSkinning` is null for a static load, which then refuses a skinned file, and the reverse.
bool LoadFromReader(BinaryReader& reader, size_t fileSize, MeshGeometry& out, MeshSkinning* outSkinning,
                    std::string* error)
{
    out = {};

    if (fileSize < sizeof(SmeshFileHeader))
        return Fail(error, "file too small");

    SmeshFileHeader header{};
    if (!ReadObjectAt(reader, 0, header))
        return Fail(error, "could not read header");

    if (std::memcmp(header.Magic, "SMSH", 4) != 0)
        return Fail(error, "invalid magic");
    if (header.Version != kSmeshFormatVersion)
        return Fail(error, std::format("unsupported version {}", header.Version));
    const bool skinned = (header.Flags & kSmeshFlagSkinned) != 0;
    if ((header.Flags & ~(kSmeshFlagSkinned | kSmeshFlagLightmapUv)) != 0)
        return Fail(error, "unsupported flags");
    // Enforce the static/skinned split at the byte boundary: the type the
    // caller asked for must match the type the file carries.
    if (skinned && outSkinning == nullptr)
        return Fail(error, "skinned mesh read through the static path");
    if (!skinned && outSkinning != nullptr)
        return Fail(error, "static mesh read through the skinned path");
    if (!skinned
        && (header.JointCount != 0 || header.SkinningDataOffset != 0 || header.SkeletonPathOffset != 0))
        return Fail(error, "non-skinned mesh has skinning fields set");
    if (header.HeaderSize != sizeof(SmeshFileHeader))
        return Fail(error, "header size mismatch");
    if (header.VertexStride != sizeof(StaticMeshVertex))
        return Fail(error, "vertex stride mismatch");
    if (header.IndexFormat != SmeshIndexFormat::UInt32)
        return Fail(error, "unsupported index format");
    if (header.Topology != SmeshTopology::TriangleList)
        return Fail(error, "unsupported topology");
    if (header.VertexCount == 0 || header.IndexCount == 0 || header.SectionCount == 0)
        return Fail(error, "vertex/index/section counts must be nonzero");

    const uint64_t sectionBytes = uint64_t(sizeof(SmeshSectionRecord)) * header.SectionCount;
    const uint64_t vertexBytes = uint64_t(sizeof(StaticMeshVertex)) * header.VertexCount;
    const uint64_t indexBytes = uint64_t(sizeof(uint32_t)) * header.IndexCount;

    const ByteRegion sections{
        .Offset = header.SectionTableOffset,
        .Size = sectionBytes,
    };
    const ByteRegion vertices{
        .Offset = header.VertexDataOffset,
        .Size = vertexBytes,
    };
    const ByteRegion indices{
        .Offset = header.IndexDataOffset,
        .Size = indexBytes,
    };

    if (!IsRegionWithinFile(sections, fileSize)
        || !IsRegionWithinFile(vertices, fileSize)
        || !IsRegionWithinFile(indices, fileSize)
        || RegionsOverlap(sections, vertices)
        || RegionsOverlap(sections, indices)
        || RegionsOverlap(vertices, indices))
        return Fail(error, "invalid offsets");

    std::vector<SmeshSectionRecord> records;
    if (!ReadArrayAt(reader, header.SectionTableOffset, header.SectionCount, records))
        return Fail(error, "could not read section table");
    if (!ReadArrayAt(reader, header.VertexDataOffset, header.VertexCount, out.Vertices))
        return Fail(error, "could not read vertex data");
    if (!ReadArrayAt(reader, header.IndexDataOffset, header.IndexCount, out.Indices))
        return Fail(error, "could not read index data");

    if (skinned)
    {
        // Skinning stream and skeleton path follow the index data. The path
        // is a u32 length + bytes; bound every field against the file before
        // reading (the ByteRegion discipline the static regions already use).
        const uint64_t skinBytes = uint64_t(sizeof(MeshSkinInfluence)) * header.VertexCount;
        const ByteRegion skinning{ .Offset = header.SkinningDataOffset, .Size = skinBytes };
        const ByteRegion pathLen{ .Offset = header.SkeletonPathOffset, .Size = sizeof(uint32_t) };

        if (header.JointCount == 0
            || !IsRegionWithinFile(skinning, fileSize)
            || !IsRegionWithinFile(pathLen, fileSize)
            || RegionsOverlap(indices, skinning)
            || RegionsOverlap(skinning, pathLen))
            return Fail(error, "invalid skinning offsets");

        MeshSkinning skin;
        skin.JointCount = header.JointCount;
        if (!ReadArrayAt(reader, header.SkinningDataOffset, header.VertexCount, skin.Influences))
            return Fail(error, "could not read skinning data");

        uint32_t pathLength = 0;
        if (!ReadObjectAt(reader, header.SkeletonPathOffset, pathLength))
            return Fail(error, "could not read skeleton path length");
        const ByteRegion pathData{
            .Offset = header.SkeletonPathOffset + sizeof(uint32_t),
            .Size = pathLength,
        };
        if (pathLength == 0 || !IsRegionWithinFile(pathData, fileSize))
            return Fail(error, "invalid skeleton path");

        std::vector<char> pathBytes;
        if (!ReadArrayAt(reader, static_cast<size_t>(pathData.Offset), pathLength, pathBytes))
            return Fail(error, "could not read skeleton path");
        skin.SkeletonPath.assign(pathBytes.begin(), pathBytes.end());
        *outSkinning = std::move(skin);
    }

    out.LocalBounds = ReadBounds(header.BoundsMin, header.BoundsMax);
    out.Sections.reserve(records.size());
    for (size_t sectionIndex = 0; sectionIndex < records.size(); ++sectionIndex)
    {
        const SmeshSectionRecord& record = records[sectionIndex];
        if (record.Reserved0 != 0)
        {
            out = {};
            return Fail(error, std::format("section {} reserved field must be zero", sectionIndex));
        }

        StaticMeshSection section;
        section.IndexOffset = record.IndexOffset;
        section.IndexCount = record.IndexCount;
        section.VertexOffset = record.VertexOffset;
        section.VertexCount = record.VertexCount;
        section.MaterialSlot = record.MaterialSlot;
        section.LocalBounds = ReadBounds(record.BoundsMin, record.BoundsMax);
        out.Sections.push_back(section);
    }

    const MeshValidationResult validation = skinned
        ? ValidateSkinnedMeshData(SkinnedMeshData{ out, *outSkinning })
        : ValidateMeshGeometry(out);
    if (!validation.IsValid())
    {
        out = {};
        if (outSkinning != nullptr)
            *outSkinning = {};
        return Fail(error, FormatMeshValidationErrors(validation));
    }

    return true;
}

bool LoadFromBytes(std::span<const std::byte> bytes, MeshGeometry& out, MeshSkinning* outSkinning, std::string* error)
{
    MemoryStreamBuffer buffer(bytes);
    std::istream stream(&buffer);
    BinaryReader reader(stream);
    return LoadFromReader(reader, bytes.size(), out, outSkinning, error);
}
} // namespace

bool LoadMeshFromBytes(std::span<const std::byte> bytes, MeshGeometry& out, std::string* error)
{
    return LoadFromBytes(bytes, out, nullptr, error);
}

bool LoadMeshFromFile(const std::filesystem::path& path, MeshGeometry& out, std::string* error)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = stream.is_open() ? std::streamoff(stream.tellg()) : -1;
    if (size < 0)
        return Fail(error, "could not open the file");
    stream.seekg(0, std::ios::beg);
    BinaryReader reader(stream);
    return LoadFromReader(reader, static_cast<size_t>(size), out, nullptr, error);
}

bool LoadSkinnedMeshFromBytes(std::span<const std::byte> bytes, SkinnedMeshData& out, std::string* error)
{
    out = {};
    return LoadFromBytes(bytes, out.Geometry, &out.Skinning, error);
}
