#include <assets/package/PackageReader.h>

#include <core/compression/Zstd.h>
#include <core/hash/ContentHash.h>

#include <format>
#include <optional>
#include <utility>

namespace
{
    template <typename T>
    bool ReadValueAt(const IByteRange& bytes, std::uint64_t offset, T& value)
    {
        return bytes.ReadAt(offset, std::as_writable_bytes(std::span(&value, 1)));
    }

    std::shared_ptr<const PackageReader> Refuse(std::string& error, std::string why)
    {
        error = std::move(why);
        return nullptr;
    }

    // What is wrong with the volume's two ends, nothing when it is whole.
    std::string ReadVolumeEnds(const IByteRange& volume, PackageVolumeFooter& footer)
    {
        BinaryHeader header;
        if (volume.Size() < sizeof(header) + sizeof(footer) || !ReadValueAt(volume, 0, header)
            || header.Magic != kPackageVolumeHeader.Magic)
            return "is not part of a package";
        if (header.Version != kPackageVolumeHeader.Version)
            return std::format("is of package version {}, which this build does not read (package the content again)",
                               header.Version);
        const std::uint64_t footerOffset = volume.Size() - sizeof(footer);
        if (!ReadValueAt(volume, footerOffset, footer) || footer.Closing.Magic != header.Magic
            || footer.Closing.Version != header.Version || footer.TableOffset > footerOffset
            || footer.TableSize != footerOffset - footer.TableOffset)
            return "is cut short or damaged at its end";
        return {};
    }

    // What is wrong with the blob, given the end of the last one in its volume.
    std::string CheckBlob(const PackageBlob& blob, std::uint64_t from, std::uint64_t blobsEnd)
    {
        if (blob.Offset < from || blob.Offset > blobsEnd || blob.StoredSize > blobsEnd - blob.Offset)
            return "lies outside its volume";
        switch (blob.Codec)
        {
        case PackageCodec::Raw:
            return blob.StoredSize == blob.RawSize ? std::string() : "has two sizes";
        case PackageCodec::Zstd:
            return blob.StoredSize < blob.RawSize ? std::string() : "is no smaller for being compressed";
        }
        return "is stored in a way this build does not read";
    }

    // What is wrong with the volume, nothing when the table's blobs for it are all there.
    std::string CheckVolume(const IByteRange& volume, std::span<const PackageBlob> blobs)
    {
        PackageVolumeFooter footer;
        if (std::string wrong = ReadVolumeEnds(volume, footer); !wrong.empty())
            return wrong;
        if (footer.BlobsHash != HashBytes64(std::as_bytes(blobs)))
            return "is not from the same build of the package as the first";
        std::uint64_t from = sizeof(BinaryHeader);
        for (const PackageBlob& blob : blobs)
        {
            if (const std::string wrong = CheckBlob(blob, from, footer.TableOffset); !wrong.empty())
                return "holds a blob that " + wrong;
            from = blob.Offset + blob.StoredSize;
        }
        return {};
    }

    // What is wrong with the table by itself.
    std::string CheckTable(const PackageTable& table)
    {
        std::uint32_t volume = 0;
        for (const PackageBlob& blob : table.Blobs)
        {
            if (blob.Volume != volume && blob.Volume != volume + 1)
                return "lists its volumes out of order";
            volume = blob.Volume;
        }
        for (const ContentManifestEntry& entry : table.Entries)
        {
            const std::optional<PackageBlobId> blob = PackageBlobOf(entry);
            if (!blob || blob->Value >= table.Blobs.size())
                return std::format("has no blob for '{}'", entry.Path);
            if (table.Blobs[blob->Value].RawHash != entry.ContentHash)
                return std::format("has the wrong blob for '{}'", entry.Path);
        }
        return {};
    }

    // What is wrong with the table in the package's first volume, nothing once `table` holds it.
    std::string ReadTable(const IByteRange& first, PackageTable& table)
    {
        PackageVolumeFooter footer;
        if (std::string wrong = ReadVolumeEnds(first, footer); !wrong.empty())
            return wrong;
        if (footer.TableSize == 0)
            return "is a later volume of a package, not its first";
        std::vector<std::byte> bytes(footer.TableSize);
        if (!first.ReadAt(footer.TableOffset, bytes))
            return "could not be read";
        std::string error;
        return DecodePackageTable(bytes, table, error) ? CheckTable(table) : "cannot be opened: " + error;
    }
}

PackageReader::PackageReader(PackageTable table, std::vector<std::shared_ptr<const IByteRange>> volumes)
    : Table(std::move(table))
    , Volumes(std::move(volumes))
{
}

std::shared_ptr<const PackageReader> PackageReader::Open(const VolumeSource& volumeAt, std::string& error)
{
    std::vector<std::shared_ptr<const IByteRange>> volumes{ volumeAt(0) };
    if (volumes.front() == nullptr)
        return Refuse(error, "the package could not be opened");
    PackageTable table;
    if (const std::string wrong = ReadTable(*volumes.front(), table); !wrong.empty())
        return Refuse(error, "the package " + wrong);

    const std::uint32_t count = table.Blobs.empty() ? 1 : table.Blobs.back().Volume + 1;
    for (std::uint32_t volume = 0; volume < count; ++volume)
    {
        if (volume > 0)
            volumes.push_back(volumeAt(volume));
        if (volumes.back() == nullptr)
            return Refuse(error, std::format("volume {} of the package could not be opened", volume));
        if (const std::string wrong = CheckVolume(*volumes.back(), PackageVolumeBlobs(table.Blobs, volume)); !wrong.empty())
            return Refuse(error, std::format("volume {} of the package {}", volume, wrong));
    }
    return std::shared_ptr<const PackageReader>(new PackageReader(std::move(table), std::move(volumes)));
}

std::shared_ptr<const PackageReader> PackageReader::OpenFiles(const std::filesystem::path& first, std::string& error)
{
    return Open([&](std::uint32_t volume) { return OpenFileRange(PackageVolumeFile(first, volume)); }, error);
}

bool PackageReader::Read(PackageBlobId id, std::vector<std::byte>& out, std::string& error) const
{
    if (id.Value >= Table.Blobs.size())
    {
        error = std::format("the package has no blob {}", id.Value);
        return false;
    }
    const PackageBlob& blob = Table.Blobs[id.Value];
    if (blob.RawSize > kMaxPackagedAssetBytes)
    {
        error = std::format("it is {} bytes, and an asset in a package may be {}", blob.RawSize, kMaxPackagedAssetBytes);
        return false;
    }
    out.resize(blob.RawSize);
    const bool compressed = blob.Codec == PackageCodec::Zstd;
    std::vector<std::byte> stored(compressed ? blob.StoredSize : 0);
    if (!Volumes[blob.Volume]->ReadAt(blob.Offset, compressed ? stored : out))
    {
        error = "the package could not be read";
        return false;
    }
    if ((compressed && !ZstdDecompress(stored, out)) || HashBytes64(out) != blob.RawHash)
    {
        error = "its bytes in the package are damaged";
        return false;
    }
    return true;
}
