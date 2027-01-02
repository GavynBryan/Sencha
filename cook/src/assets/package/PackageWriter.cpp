#include <assets/package/PackageWriter.h>

#include <assets/package/PackageFormat.h>
#include <core/compression/Zstd.h>
#include <core/hash/ContentHash.h>

#include <algorithm>
#include <array>
#include <format>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
    constexpr int kZstdLevel = 9;
    constexpr std::uint64_t kPageBytes = 4096;
    constexpr std::uint64_t kSmallBlobAlignment = 16;
    constexpr std::uint64_t kSmallBlobBytes = 64 * 1024;

    std::uint64_t AlignmentOf(const PackageBlob& blob)
    {
        const bool small = blob.Codec == PackageCodec::Zstd && blob.StoredSize < kSmallBlobBytes;
        return small ? kSmallBlobAlignment : kPageBytes;
    }

    bool SavesFivePercent(std::size_t stored, std::size_t raw)
    {
        return stored < raw && (raw - stored) * 20 >= raw;
    }

    template <typename T>
    std::span<const std::byte> BytesOf(const T& value)
    {
        return std::as_bytes(std::span(&value, 1));
    }

    class PackageBuilder
    {
    public:
        PackageBuilder(std::uint64_t volumeBytes, IPackageOutput& output)
            : VolumeBytes(volumeBytes)
            , Output(output)
        {
        }

        bool AddRun(const PackagedRun& run)
        {
            AtRunStart = true;
            return std::ranges::all_of(run, [&](const ContentRootAsset& asset) { return AddAsset(asset); });
        }

        void List(PackageGroupListing group)
        {
            // Nothing that changes with its bytes: an edit to a picture leaves the server's package as it was.
            for (ContentManifestEntry& entry : group.Entries)
            {
                entry.Blob.clear();
                entry.ContentHash = 0;
                entry.Format = {};
            }
            Table.OtherGroups.push_back(std::move(group));
        }

        bool Finish(const std::string& build)
        {
            Table.Build = build;
            if (Report.VolumeSizes.empty() && !BeginVolume())
                return false;
            for (std::uint32_t volume = 1; volume < Report.VolumeSizes.size(); ++volume)
                if (!EndVolume(volume, {}))
                    return false;
            const std::vector<std::byte> table = EncodePackageTable(Table);
            if (table.empty())
                return Fail("its table of contents could not be made");
            return EndVolume(0, table) && Output.Finish(Error);
        }

        PackageReport Report;
        std::string Error;

    private:
        bool Fail(std::string why)
        {
            Error = std::move(why);
            return false;
        }

        bool AddAsset(const ContentRootAsset& asset)
        {
            const std::string& path = asset.Entry.Path;
            std::vector<std::byte> raw;
            std::string why = "it has no content";
            if (!Paths.insert(path).second)
                return Fail(std::format("'{}' is listed twice", path));
            if (asset.Content == nullptr || !asset.Content->Read(raw, why))
                return Fail(std::format("'{}' could not be read: {}", path, why));
            if (raw.size() > kMaxPackagedAssetBytes)
                return Fail(std::format("'{}' is {} bytes, and an asset in a package may be {}", path, raw.size(),
                                        kMaxPackagedAssetBytes));
            const std::uint64_t hash = HashBytes64(raw);
            if (asset.Entry.ContentHash != hash)
                return Fail(std::format("'{}' is not what the content manifest says it is (cook the content again)", path));

            std::optional<PackageBlobId> blob = FindBlob(raw, hash);
            if (!blob)
                blob = AddBlob(raw, hash, asset.Content);
            if (!blob)
                return false;
            Table.Entries.push_back(asset.Entry);
            Table.Entries.back().Blob = PackageBlobKey(*blob);
            ++Report.Assets;
            return true;
        }

        std::optional<PackageBlobId> FindBlob(std::span<const std::byte> raw, std::uint64_t hash) const
        {
            const auto [first, last] = BlobsByHash.equal_range(hash);
            for (auto it = first; it != last; ++it)
            {
                std::vector<std::byte> held;
                std::string unread;
                if (Table.Blobs[it->second.Value].RawSize == raw.size() && Contents[it->second.Value]->Read(held, unread)
                    && std::ranges::equal(held, raw))
                    return it->second;
            }
            return std::nullopt;
        }

        std::optional<PackageBlobId> AddBlob(std::span<const std::byte> raw, std::uint64_t hash,
                                             const std::shared_ptr<const IAssetContent>& content)
        {
            const std::vector<std::byte> compressed = ZstdCompress(raw, kZstdLevel);
            const bool isCompressed = !compressed.empty() && SavesFivePercent(compressed.size(), raw.size());
            const std::span<const std::byte> stored = isCompressed ? std::span<const std::byte>(compressed) : raw;
            if (!BeginVolumeIfDue())
                return std::nullopt;

            PackageBlob blob{ .StoredSize = stored.size(),
                              .RawSize = raw.size(),
                              .RawHash = hash,
                              .Volume = static_cast<std::uint32_t>(Report.VolumeSizes.size() - 1),
                              .Codec = isCompressed ? PackageCodec::Zstd : PackageCodec::Raw };
            if (!Pad(blob.Volume, AlignmentOf(blob)))
                return std::nullopt;
            blob.Offset = Report.VolumeSizes.back();
            if (!Append(blob.Volume, stored))
                return std::nullopt;

            const PackageBlobId id{ static_cast<std::uint32_t>(Table.Blobs.size()) };
            Table.Blobs.push_back(blob);
            Contents.push_back(content);
            BlobsByHash.emplace(hash, id);
            ++Report.Blobs;
            Report.RawBytes += raw.size();
            Report.StoredBytes += stored.size();
            return id;
        }

        bool BeginVolumeIfDue()
        {
            const bool full = AtRunStart && !Report.VolumeSizes.empty() && Report.VolumeSizes.back() >= VolumeBytes;
            AtRunStart = false;
            return (full || Report.VolumeSizes.empty()) ? BeginVolume() : true;
        }

        bool BeginVolume()
        {
            Report.VolumeSizes.push_back(0);
            return Append(static_cast<std::uint32_t>(Report.VolumeSizes.size() - 1), BytesOf(kPackageVolumeHeader));
        }

        bool EndVolume(std::uint32_t volume, std::span<const std::byte> table)
        {
            if (!Pad(volume, kSmallBlobAlignment))
                return false;
            const PackageVolumeFooter footer{ .BlobsHash =
                                                  HashBytes64(std::as_bytes(PackageVolumeBlobs(Table.Blobs, volume))),
                                              .TableOffset = Report.VolumeSizes[volume],
                                              .TableSize = table.size() };
            return Append(volume, table) && Append(volume, BytesOf(footer));
        }

        bool Pad(std::uint32_t volume, std::uint64_t alignment)
        {
            static constexpr std::array<std::byte, kPageBytes> kZeros{};
            const std::uint64_t past = Report.VolumeSizes[volume] % alignment;
            return past == 0 || Append(volume, std::span(kZeros).first(alignment - past));
        }

        bool Append(std::uint32_t volume, std::span<const std::byte> bytes)
        {
            if (!Output.Append(volume, bytes))
                return Fail(std::format("volume {} could not be written", volume));
            Report.VolumeSizes[volume] += bytes.size();
            return true;
        }

        const std::uint64_t VolumeBytes;
        IPackageOutput& Output;
        PackageTable Table;
        // By blob, to compare a later asset's bytes with.
        std::vector<std::shared_ptr<const IAssetContent>> Contents;
        std::unordered_multimap<std::uint64_t, PackageBlobId> BlobsByHash;
        std::unordered_set<std::string> Paths;
        bool AtRunStart = true;
    };
}

std::optional<PackageReport> WritePackage(const PackageContents& contents, std::uint64_t volumeBytes,
                                          IPackageOutput& output, std::string& error)
{
    PackageBuilder package(volumeBytes, output);
    for (const PackageGroupListing& group : contents.OtherGroups)
        package.List(group);
    if (std::ranges::all_of(contents.Runs, [&](const PackagedRun& run) { return package.AddRun(run); }) && package.Finish(contents.Build))
        return std::move(package.Report);
    error = std::move(package.Error);
    return std::nullopt;
}
