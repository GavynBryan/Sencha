#include "../support/MemoryPackage.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstring>

namespace
{
    std::vector<PackagedRun> ThreeRuns()
    {
        return { { AssetOf("asset://a", RepeatedBytes(500, 'a')), AssetOf("asset://noise", NoiseBytes(5000, 1)) },
                 { AssetOf("asset://b", RepeatedBytes(300, 'b')), AssetOf("asset://big", NoiseBytes(70000, 2)) },
                 { AssetOf("asset://c", RepeatedBytes(100, 'c')) } };
    }

    std::string ErrorOf(const std::vector<PackagedRun>& runs)
    {
        MemoryPackage package;
        std::string error;
        EXPECT_FALSE(WritePackage({ .Runs = runs }, kDefaultPackageVolumeBytes, package, error));
        return error;
    }

    // Other bytes with the same XXH64: a change to one word of a lane, undone by the next.
    std::vector<std::byte> SameHashOtherBytes(const std::vector<std::byte>& bytes)
    {
        constexpr std::uint64_t kPrime1 = 0x9E3779B185EBCA87ULL;
        constexpr std::uint64_t kPrime2 = 0xC2B2AE3D27D4EB4FULL;
        std::uint64_t inverse = 1;
        for (int i = 0; i < 6; ++i)
            inverse *= 2 - kPrime2 * inverse;
        const auto laneAfter = [&](std::uint64_t word) {
            return std::rotl(kPrime1 + kPrime2 + word * kPrime2, 31) * kPrime1;
        };
        std::uint64_t words[8];
        std::memcpy(words, bytes.data(), sizeof(words));
        const std::uint64_t changed = words[0] + 1;
        words[4] += (laneAfter(words[0]) - laneAfter(changed)) * inverse;
        words[0] = changed;
        std::vector<std::byte> other(sizeof(words));
        std::memcpy(other.data(), words, sizeof(words));
        return other;
    }
}

TEST(PackageWriter, TheSameRunsGiveTheSameBytes)
{
    EXPECT_EQ(Packaged(ThreeRuns(), 4000).Volumes, Packaged(ThreeRuns(), 4000).Volumes);
}

TEST(PackageWriter, BlobsStandInTheOrderOfTheRuns)
{
    std::vector<std::uint64_t> hashes;
    for (const PackagedRun& run : ThreeRuns())
        for (const ContentRootAsset& asset : run)
            hashes.push_back(asset.Entry.ContentHash);
    std::vector<std::uint64_t> packaged;
    for (const PackageBlob& blob : Packaged(ThreeRuns()).Table().Blobs)
        packaged.push_back(blob.RawHash);
    EXPECT_EQ(packaged, hashes);
}

TEST(PackageWriter, SameBytesUnderTwoPathsAreStoredOnce)
{
    const std::vector<std::byte> same = NoiseBytes(2000, 3);
    const std::vector<PackagedRun> runs{ { AssetOf("asset://one", same) },
                                         { AssetOf("asset://two", same), AssetOf("asset://three", NoiseBytes(2000, 4)) } };
    MemoryPackage package;
    std::string error;
    const std::optional<PackageReport> report = WritePackage({ .Runs = runs }, kDefaultPackageVolumeBytes, package, error);
    ASSERT_TRUE(report) << error;
    EXPECT_EQ(report->Assets, 3u);
    EXPECT_EQ(report->Blobs, 2u);
    EXPECT_EQ(report->RawBytes, 4000u);
    const PackageTable table = package.Table();
    ASSERT_EQ(table.Entries.size(), 3u);
    EXPECT_EQ(PackageBlobOf(table.Entries[0]), PackageBlobOf(table.Entries[2])) << "one and two";
    EXPECT_NE(PackageBlobOf(table.Entries[0]), PackageBlobOf(table.Entries[1])) << "one and three";
}

TEST(PackageWriter, OtherBytesWithTheSameHashAreABlobOfTheirOwn)
{
    const std::vector<std::byte> bytes = NoiseBytes(64, 5);
    const std::vector<std::byte> other = SameHashOtherBytes(bytes);
    ASSERT_NE(bytes, other);
    ASSERT_EQ(HashBytes64(bytes), HashBytes64(other));

    const MemoryPackage package = Packaged({ { AssetOf("asset://a", bytes), AssetOf("asset://b", other) } });
    std::string error;
    const std::shared_ptr<const PackageReader> reader = package.Open(error);
    ASSERT_NE(reader, nullptr) << error;
    std::vector<std::byte> read;
    ASSERT_TRUE(reader->Read(*PackageBlobOf(reader->Entries()[1]), read, error)) << error;
    EXPECT_EQ(read, other);
}

TEST(PackageWriter, ABlobThatSavesUnderFivePercentIsStoredRaw)
{
    const auto codecWith = [](std::size_t zeros) {
        std::vector<std::byte> bytes = NoiseBytes(10000, 6);
        std::fill_n(bytes.begin(), zeros, std::byte{});
        return Packaged({ { AssetOf("asset://a", bytes) } }).Table().Blobs.front().Codec;
    };
    EXPECT_EQ(codecWith(0), PackageCodec::Raw);
    EXPECT_EQ(codecWith(450), PackageCodec::Raw);
    EXPECT_EQ(codecWith(600), PackageCodec::Zstd);
}

TEST(PackageWriter, EveryBlobIsAlignedAndEveryGapIsZero)
{
    std::vector<PackagedRun> runs = ThreeRuns();
    std::vector<std::byte> halfNoise = NoiseBytes(200000, 7);
    std::fill_n(halfNoise.begin(), 100000, std::byte{});
    runs.push_back({ AssetOf("asset://half", halfNoise), AssetOf("asset://empty", {}) });
    const MemoryPackage package = Packaged(runs, 4000);
    ASSERT_GT(package.Volumes.size(), 1u);

    const PackageTable table = package.Table();
    for (std::uint32_t volume = 0; volume < package.Volumes.size(); ++volume)
    {
        const auto isZero = [](std::byte byte) { return byte == std::byte{}; };
        std::uint64_t end = sizeof(BinaryHeader);
        const auto gapIsZero = [&](std::uint64_t to) {
            return std::ranges::all_of(std::span(package.Volumes[volume]).subspan(end, to - end), isZero);
        };
        for (const PackageBlob& blob : PackageVolumeBlobs(table.Blobs, volume))
        {
            const bool paged = blob.Codec == PackageCodec::Raw || blob.StoredSize >= 64 * 1024;
            EXPECT_EQ(blob.Offset % (paged ? 4096 : 16), 0u);
            EXPECT_TRUE(gapIsZero(blob.Offset));
            end = blob.Offset + blob.StoredSize;
        }
        EXPECT_TRUE(gapIsZero(package.FooterOf(volume).TableOffset));
    }
}

TEST(PackageWriter, AVolumeEndsOnlyWhereARunDoes)
{
    // Every run but the last passes the cap, so each begins the next volume.
    const PackageTable table = Packaged(ThreeRuns(), 4000).Table();
    std::vector<std::uint32_t> volumes;
    for (const PackageBlob& blob : table.Blobs)
        volumes.push_back(blob.Volume);
    EXPECT_EQ(volumes, (std::vector<std::uint32_t>{ 0, 0, 1, 1, 2 }));
}

TEST(PackageWriter, AVolumeAtItsCapIsFullAndOneByteUnderIsNot)
{
    const PackagedRun first{ AssetOf("asset://a", NoiseBytes(100, 8)) };
    const PackagedRun second{ AssetOf("asset://b", NoiseBytes(100, 9)) };
    constexpr std::uint64_t kFirstRunEnds = 4096 + 100;
    EXPECT_EQ(Packaged({ first, second }, kFirstRunEnds).Volumes.size(), 2u);
    EXPECT_EQ(Packaged({ first, second }, kFirstRunEnds + 1).Volumes.size(), 1u);
}

TEST(PackageWriter, ARunThatAddsNoBlobBeginsNoVolume)
{
    const std::vector<std::byte> same = NoiseBytes(5000, 10);
    const MemoryPackage package = Packaged({ { AssetOf("asset://a", same) }, { AssetOf("asset://b", same) } }, 1);
    EXPECT_EQ(package.Volumes.size(), 1u);
}

TEST(PackageWriter, ReportsTheSizeOfEachVolume)
{
    MemoryPackage package;
    std::string error;
    const std::optional<PackageReport> report = WritePackage({ .Runs = ThreeRuns() }, 4000, package, error);
    ASSERT_TRUE(report) << error;
    ASSERT_EQ(report->VolumeSizes.size(), package.Volumes.size());
    for (std::size_t volume = 0; volume < package.Volumes.size(); ++volume)
        EXPECT_EQ(report->VolumeSizes[volume], package.Volumes[volume].size());
}

TEST(PackageWriter, NamesTheAssetItCannotPackage)
{
    EXPECT_NE(ErrorOf({ { AssetOf("asset://a", {}) }, { AssetOf("asset://a", {}) } }).find("'asset://a' is listed twice"),
              std::string::npos);

    ContentRootAsset stale = AssetOf("asset://stale", NoiseBytes(10, 11));
    stale.Content = MemoryContent(NoiseBytes(10, 12));
    EXPECT_NE(ErrorOf({ { stale } }).find("'asset://stale' is not what the content manifest says"), std::string::npos);

    ContentRootAsset missing = AssetOf("asset://missing", {});
    missing.Content = nullptr;
    EXPECT_NE(ErrorOf({ { missing } }).find("'asset://missing' could not be read"), std::string::npos);
}

TEST(PackageWriter, FinishesAPackageOnceAndAFailedOneNever)
{
    ContentRootAsset missing = AssetOf("asset://missing", {});
    missing.Content = nullptr;
    const ContentRootAsset good = AssetOf("asset://good", NoiseBytes(10, 13));
    EXPECT_EQ(Packaged({ { good } }).TimesFinished, 1);
    for (const PackagedRun& run : { PackagedRun{ missing }, PackagedRun{ good, missing } })
    {
        MemoryPackage package;
        std::string error;
        EXPECT_FALSE(WritePackage({ .Runs = { run } }, 1, package, error));
        EXPECT_EQ(package.TimesFinished, 0);
    }
}

TEST(PackageWriter, AnOutputThatFailsFailsThePackage)
{
    class FullDisk final : public IPackageOutput
    {
    public:
        [[nodiscard]] bool Append(std::uint32_t, std::span<const std::byte>) override { return Left-- > 0; }
        [[nodiscard]] bool Finish(std::string&) override
        {
            ADD_FAILURE() << "finished a package that failed";
            return true;
        }
        int Left = 0;
    };
    MemoryPackage whole;
    std::string error;
    ASSERT_TRUE(WritePackage({ .Runs = ThreeRuns() }, 4000, whole, error));
    for (int writes = 0; writes < 12; ++writes)
    {
        FullDisk disk;
        disk.Left = writes;
        error.clear();
        EXPECT_FALSE(WritePackage({ .Runs = ThreeRuns() }, 4000, disk, error)) << writes;
        EXPECT_NE(error.find("could not be written"), std::string::npos) << writes;
    }
}

TEST(PackageWriter, AnAssetMayBeAsLargeAsTheLimitAndNoLarger)
{
    class Zeros final : public IAssetContent
    {
    public:
        explicit Zeros(std::size_t size) : Size(size) {}
        [[nodiscard]] bool Read(std::vector<std::byte>& out, std::string&) const override
        {
            out.assign(Size, std::byte{});
            return true;
        }
        std::size_t Size;
    };
    const auto zeros = [](std::size_t size) {
        return ContentRootAsset{ .Entry = { .Path = "asset://large",
                                         .Type = AssetType::Data,
                                         .ContentHash = HashBytes64(std::vector<std::byte>(size)),
                                         .Blob = {} },
                              .Content = std::make_shared<Zeros>(size) };
    };
    const MemoryPackage package = Packaged({ { zeros(kMaxPackagedAssetBytes) } });
    std::string error;
    const std::shared_ptr<const PackageReader> reader = package.Open(error);
    ASSERT_NE(reader, nullptr) << error;
    std::vector<std::byte> read;
    EXPECT_TRUE(reader->Read(PackageBlobId{ 0 }, read, error)) << error;
    EXPECT_EQ(read.size(), kMaxPackagedAssetBytes);

    EXPECT_NE(ErrorOf({ { zeros(kMaxPackagedAssetBytes + 1) } }).find("'asset://large' is 268435457 bytes"),
              std::string::npos);
}
