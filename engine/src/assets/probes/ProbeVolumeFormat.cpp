#include <assets/probes/ProbeVolumeFormat.h>

#include <core/serialization/BinaryFormat.h>

#include <cmath>
#include <cstring>

namespace
{
    struct VolumeTableEntry
    {
        float Origin[3] = {};
        float CellSize = 1.0f;
        std::uint32_t Dims[3] = {};
        std::int32_t Priority = 0;
        std::uint32_t StableIndex = 0;
    };

    bool WriteVolumeTable(BinaryWriter& writer, const ProbeVolumeFile& file)
    {
        ChunkWriter chunk;
        if (!chunk.Begin(writer, kProbeChunkVolumeTable, 1))
            return false;
        if (!writer.Write(static_cast<std::uint32_t>(file.Volumes.size())))
            return false;
        for (const ProbeVolumeRecord& volume : file.Volumes)
        {
            VolumeTableEntry entry;
            entry.Origin[0] = volume.Grid.Origin.X;
            entry.Origin[1] = volume.Grid.Origin.Y;
            entry.Origin[2] = volume.Grid.Origin.Z;
            entry.CellSize = volume.Grid.CellSize;
            entry.Dims[0] = volume.Grid.DimsX;
            entry.Dims[1] = volume.Grid.DimsY;
            entry.Dims[2] = volume.Grid.DimsZ;
            entry.Priority = volume.Priority;
            entry.StableIndex = volume.StableIndex;
            if (!writer.Write(entry))
                return false;
        }
        return chunk.End(writer);
    }

    bool WriteShChunk(BinaryWriter& writer, std::uint32_t volumeIndex,
                      const ProbeVolumeRecord& volume)
    {
        ChunkWriter chunk;
        if (!chunk.Begin(writer, kProbeChunkShL1, 1))
            return false;
        if (!writer.Write(volumeIndex))
            return false;
        if (!volume.ShHalf.empty()
            && !writer.WriteBytes(
                reinterpret_cast<const char*>(volume.ShHalf.data()),
                static_cast<std::streamsize>(volume.ShHalf.size() * sizeof(std::uint16_t))))
            return false;
        return chunk.End(writer);
    }

    bool WriteValidityChunk(BinaryWriter& writer, std::uint32_t volumeIndex,
                            const ProbeVolumeRecord& volume)
    {
        ChunkWriter chunk;
        if (!chunk.Begin(writer, kProbeChunkValidity, 1))
            return false;
        if (!writer.Write(volumeIndex))
            return false;
        if (!volume.ValidityBits.empty()
            && !writer.WriteBytes(
                reinterpret_cast<const char*>(volume.ValidityBits.data()),
                static_cast<std::streamsize>(volume.ValidityBits.size())))
            return false;
        return chunk.End(writer);
    }
}

bool WriteProbeVolumeFile(BinaryWriter& writer, const ProbeVolumeFile& file)
{
    if (!WriteBinaryHeader(writer, kProbeFileMagic, kProbeFormatVersion))
        return false;
    if (!WriteVolumeTable(writer, file))
        return false;
    for (std::uint32_t i = 0; i < file.Volumes.size(); ++i)
    {
        if (!WriteShChunk(writer, i, file.Volumes[i]))
            return false;
        if (!file.Volumes[i].ValidityBits.empty()
            && !WriteValidityChunk(writer, i, file.Volumes[i]))
            return false;
    }
    return true;
}

bool ReadProbeVolumeFile(BinaryReader& reader, ProbeVolumeFile& file)
{
    file.Volumes.clear();

    BinaryHeader header;
    if (!ReadBinaryHeader(reader, header)
        || !ValidateBinaryHeader(header, kProbeFileMagic, kProbeFormatVersion))
        return false;

    bool sawVolumeTable = false;
    while (reader.GetStream().peek() != std::istream::traits_type::eof())
    {
        ChunkReader chunk;
        if (!chunk.ReadHeader(reader))
            return false;

        if (chunk.GetHeader().Id == kProbeChunkVolumeTable)
        {
            std::uint32_t count = 0;
            if (!reader.Read(count))
                return false;
            file.Volumes.resize(count);
            for (ProbeVolumeRecord& volume : file.Volumes)
            {
                VolumeTableEntry entry;
                if (!reader.Read(entry))
                    return false;
                volume.Grid.Origin = Vec3d(entry.Origin[0], entry.Origin[1], entry.Origin[2]);
                volume.Grid.CellSize = entry.CellSize;
                volume.Grid.DimsX = entry.Dims[0];
                volume.Grid.DimsY = entry.Dims[1];
                volume.Grid.DimsZ = entry.Dims[2];
                volume.Priority = entry.Priority;
                volume.StableIndex = entry.StableIndex;
            }
            sawVolumeTable = true;
        }
        else if (chunk.GetHeader().Id == kProbeChunkShL1 && sawVolumeTable)
        {
            std::uint32_t volumeIndex = 0;
            if (!reader.Read(volumeIndex) || volumeIndex >= file.Volumes.size())
                return false;
            ProbeVolumeRecord& volume = file.Volumes[volumeIndex];
            const std::size_t halves = static_cast<std::size_t>(volume.Grid.PointCount())
                                     * kProbeShChannels * kProbeShCoefficients;
            volume.ShHalf.resize(halves);
            if (halves > 0
                && !reader.ReadBytes(
                    reinterpret_cast<char*>(volume.ShHalf.data()),
                    static_cast<std::streamsize>(halves * sizeof(std::uint16_t))))
                return false;
        }
        else if (chunk.GetHeader().Id == kProbeChunkValidity && sawVolumeTable)
        {
            std::uint32_t volumeIndex = 0;
            if (!reader.Read(volumeIndex) || volumeIndex >= file.Volumes.size())
                return false;
            ProbeVolumeRecord& volume = file.Volumes[volumeIndex];
            const std::size_t bytes = (volume.Grid.PointCount() + 7u) / 8u;
            volume.ValidityBits.resize(bytes);
            if (bytes > 0
                && !reader.ReadBytes(
                    reinterpret_cast<char*>(volume.ValidityBits.data()),
                    static_cast<std::streamsize>(bytes)))
                return false;
        }

        // Unknown ids, and any trailing payload a newer writer appended to a
        // known chunk, skip forward-compatibly.
        if (!chunk.Skip(reader))
            return false;
    }
    return sawVolumeTable;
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
