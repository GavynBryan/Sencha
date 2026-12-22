#include <assets/probes/ProbeVolumeFormat.h>

#include <core/serialization/HashedChunkFile.h>
#include <core/serialization/Serialize.h>
#include <math/MathSchemas.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    constexpr std::uint32_t kMaxVolumes = 1u << 16;
    constexpr std::uint32_t kHalvesPerPoint = kProbeShChannels * kProbeShCoefficients;
    // The array of halves is counted in 32 bits.
    constexpr std::uint64_t kMaxPoints = std::numeric_limits<std::uint32_t>::max() / kHalvesPerPoint;

    bool IsSampleable(const GridTransform3d& grid)
    {
        const std::uint64_t layer = std::uint64_t{ grid.DimsX } * grid.DimsY;
        return layer > 0 && grid.DimsZ > 0 && layer <= kMaxPoints && layer * grid.DimsZ <= kMaxPoints
            && std::isfinite(grid.CellSize) && grid.CellSize > 0.0f && std::isfinite(grid.Origin.X)
            && std::isfinite(grid.Origin.Y) && std::isfinite(grid.Origin.Z);
    }

    std::size_t HalvesFor(const ProbeVolumeRecord& volume)
    {
        return std::size_t{ volume.Grid.PointCount() } * kHalvesPerPoint;
    }

    std::size_t ValidityBytesFor(const ProbeVolumeRecord& volume)
    {
        return (std::size_t{ volume.Grid.PointCount() } + 7u) / 8u;
    }

    bool IsComplete(const ProbeVolumeRecord& volume)
    {
        return IsSampleable(volume.Grid) && volume.ShHalf.size() == HalvesFor(volume)
            && (volume.ValidityBits.empty() || volume.ValidityBits.size() == ValidityBytesFor(volume));
    }

    bool HoldsEveryProbe(const ProbeVolumeFile& file)
    {
        return !file.Volumes.empty() && file.Volumes.size() <= kMaxVolumes
            && std::ranges::all_of(file.Volumes, IsComplete);
    }

    bool SerializeVolumeEntry(BinaryWriter& writer, const ProbeVolumeRecord& volume)
    {
        return Serialize(writer, volume.Grid.Origin) && Serialize(writer, volume.Grid.CellSize)
            && Serialize(writer, volume.Grid.DimsX) && Serialize(writer, volume.Grid.DimsY)
            && Serialize(writer, volume.Grid.DimsZ) && Serialize(writer, volume.Priority)
            && Serialize(writer, volume.StableIndex);
    }

    bool DeserializeVolumeEntry(BinaryReader& reader, ProbeVolumeRecord& volume)
    {
        return Deserialize(reader, volume.Grid.Origin) && Deserialize(reader, volume.Grid.CellSize)
            && Deserialize(reader, volume.Grid.DimsX) && Deserialize(reader, volume.Grid.DimsY)
            && Deserialize(reader, volume.Grid.DimsZ) && Deserialize(reader, volume.Priority)
            && Deserialize(reader, volume.StableIndex) && IsSampleable(volume.Grid);
    }

    // A volume's payload, once: `values` is still empty until its chunk is read.
    template <typename T>
    bool ReadVolumePayload(BinaryReader& reader, ProbeVolumeFile& file, std::vector<T> ProbeVolumeRecord::* values)
    {
        std::uint32_t volume = 0;
        return Deserialize(reader, volume) && volume < file.Volumes.size() && (file.Volumes[volume].*values).empty()
            && DeserializeTrivialArray(reader, file.Volumes[volume].*values,
                                       static_cast<std::uint32_t>(HalvesFor(file.Volumes[volume])));
    }

    bool ReadProbeChunk(BinaryReader& reader, std::uint32_t id, ProbeVolumeFile& file)
    {
        switch (id)
        {
        case kProbeChunkVolumeTable:
            return file.Volumes.empty()
                && DeserializeArray(reader, file.Volumes, DeserializeVolumeEntry, kMaxVolumes);
        case kProbeChunkShL1:
            return ReadVolumePayload(reader, file, &ProbeVolumeRecord::ShHalf);
        case kProbeChunkValidity:
            return ReadVolumePayload(reader, file, &ProbeVolumeRecord::ValidityBits);
        default:
            return true;
        }
    }
}

std::vector<std::byte> EncodeProbeVolumeFile(const ProbeVolumeFile& file)
{
    if (!HoldsEveryProbe(file))
        return {};
    HashedChunkFileWriter chunks(kProbeFileMagic, kProbeFormatVersion);
    BinaryWriter& writer = chunks.Writer();
    chunks.Chunk(kProbeChunkVolumeTable, 1,
                 [&] { return SerializeArray(writer, file.Volumes, SerializeVolumeEntry); });
    for (std::uint32_t i = 0; i < file.Volumes.size(); ++i)
    {
        const ProbeVolumeRecord& volume = file.Volumes[i];
        chunks.Chunk(kProbeChunkShL1, 1,
                     [&] { return Serialize(writer, i) && SerializeTrivialArray(writer, volume.ShHalf); });
        if (!volume.ValidityBits.empty())
            chunks.Chunk(kProbeChunkValidity, 1,
                         [&] { return Serialize(writer, i) && SerializeTrivialArray(writer, volume.ValidityBits); });
    }
    return chunks.Finish(kProbeChunkHash);
}

bool DecodeProbeVolumeFile(std::span<const std::byte> bytes, ProbeVolumeFile& file, std::string* error)
{
    file = ProbeVolumeFile{};
    const HashedChunkFileFormat format{ .Magic = kProbeFileMagic,
                                        .OldestVersion = kProbeFormatVersion,
                                        .NewestVersion = kProbeFormatVersion,
                                        .HashChunk = kProbeChunkHash,
                                        .Subject = "probe volume file",
                                        .VersionAdvice = "is not this build's (recook the zone)" };
    const auto read = [&](const ChunkHeader& chunk, BinaryReader& reader) {
        return ReadProbeChunk(reader, chunk.Id, file);
    };
    if (ReadHashedChunkFile(bytes, format, read, error) != HashedChunkFileRead::Read)
        return false;
    if (!HoldsEveryProbe(file))
    {
        if (error != nullptr)
            *error = "probe volume file does not hold every probe its volumes name";
        return false;
    }
    return true;
}

std::vector<std::uint8_t> PackValidityBits(std::span<const std::uint8_t> flags)
{
    std::vector<std::uint8_t> bits((flags.size() + 7u) / 8u, 0u);
    for (std::size_t i = 0; i < flags.size(); ++i)
        if (flags[i] != 0)
            bits[i / 8u] |= static_cast<std::uint8_t>(1u << (i % 8u));
    return bits;
}

bool ValidityBitSet(std::span<const std::uint8_t> bits, std::uint32_t index)
{
    const std::size_t byte = index / 8u;
    if (byte >= bits.size())
        return false;
    return (bits[byte] & (1u << (index % 8u))) != 0;
}
