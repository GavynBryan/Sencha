#include "../support/MemoryPackage.h"

#include <core/compression/Zstd.h>

#include <gtest/gtest.h>

#include <cstring>
#include <functional>
#include <limits>
#include <thread>

namespace
{
    const std::vector<std::vector<std::byte>> kAssets{ RepeatedBytes(3000, 'a'), NoiseBytes(700, 1),
                                                       RepeatedBytes(900, 'c'), {} };

    // Its first two assets in one volume and the others in the next.
    MemoryPackage TwoVolumes()
    {
        return Packaged({ { AssetOf("asset://0", kAssets[0]), AssetOf("asset://1", kAssets[1]) },
                          { AssetOf("asset://2", kAssets[2]), AssetOf("asset://3", kAssets[3]) } },
                        1);
    }

    std::string WhyRefused(const MemoryPackage& package)
    {
        std::string error;
        EXPECT_EQ(package.Open(error), nullptr);
        return error;
    }

    std::string WhyUnread(const MemoryPackage& package, PackageBlobId blob)
    {
        std::string error;
        const std::shared_ptr<const PackageReader> reader = package.Open(error);
        EXPECT_NE(reader, nullptr) << error;
        std::vector<std::byte> read;
        EXPECT_FALSE(reader != nullptr && reader->Read(blob, read, error));
        return error;
    }

    enum class Part : std::uint8_t
    {
        Blob,
        Padding,
        Structure,
    };

    Part PartAt(const MemoryPackage& package, std::uint32_t volume, std::uint64_t at, PackageBlobId& blob)
    {
        const PackageTable table = package.Table();
        for (blob.Value = 0; blob.Value < table.Blobs.size(); ++blob.Value)
            if (const PackageBlob& held = table.Blobs[blob.Value];
                held.Volume == volume && at >= held.Offset && at < held.Offset + held.StoredSize)
                return Part::Blob;
        return at >= sizeof(BinaryHeader) && at < package.FooterOf(volume).TableOffset ? Part::Padding : Part::Structure;
    }
}

TEST(PackageReader, ReadsEveryAssetBack)
{
    std::string error;
    const std::shared_ptr<const PackageReader> reader = TwoVolumes().Open(error);
    ASSERT_NE(reader, nullptr) << error;
    ASSERT_EQ(reader->Entries().size(), kAssets.size());
    for (std::size_t asset = 0; asset < kAssets.size(); ++asset)
    {
        const ContentManifestEntry& entry = reader->Entries()[asset];
        EXPECT_EQ(entry.Path, "asset://" + std::to_string(asset));
        EXPECT_EQ(entry.Type, AssetType::Data);
        std::vector<std::byte> read;
        ASSERT_TRUE(reader->Read(*PackageBlobOf(entry), read, error)) << error;
        EXPECT_EQ(read, kAssets[asset]);
    }
}

TEST(PackageReader, OpensAPackageOfNothing)
{
    std::string error;
    const std::shared_ptr<const PackageReader> reader = Packaged({}).Open(error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_TRUE(reader->Entries().empty());
}

TEST(PackageReader, RefusesEveryTruncationOfEveryVolume)
{
    const MemoryPackage whole = TwoVolumes();
    ASSERT_EQ(whole.Volumes.size(), 2u);
    for (std::size_t volume = 0; volume < whole.Volumes.size(); ++volume)
        for (std::size_t size = 0; size < whole.Volumes[volume].size(); ++size)
        {
            MemoryPackage cut = whole;
            cut.Volumes[volume].resize(size);
            EXPECT_FALSE(WhyRefused(cut).empty()) << volume << " at " << size;
        }
}

TEST(PackageReader, AChangedByteIsFoundWhereverItMatters)
{
    const MemoryPackage whole = TwoVolumes();
    for (std::uint32_t volume = 0; volume < whole.Volumes.size(); ++volume)
        for (std::size_t at = 0; at < whole.Volumes[volume].size(); ++at)
        {
            SCOPED_TRACE(std::to_string(volume) + " at " + std::to_string(at));
            MemoryPackage changed = whole;
            changed.Volumes[volume][at] ^= std::byte{ 0x40 };

            PackageBlobId damaged;
            const Part part = PartAt(whole, volume, at, damaged);
            std::string error;
            const std::shared_ptr<const PackageReader> reader = changed.Open(error);
            ASSERT_EQ(reader == nullptr, part == Part::Structure) << error;
            for (std::uint32_t blob = 0; reader != nullptr && blob < kAssets.size(); ++blob)
            {
                std::vector<std::byte> read;
                const bool isDamaged = part == Part::Blob && blob == damaged.Value;
                ASSERT_EQ(reader->Read(PackageBlobId{ blob }, read, error), !isDamaged) << blob;
                ASSERT_TRUE(isDamaged || read == kAssets[blob]) << blob;
            }
        }
}

TEST(PackageReader, ATableThatCountsMoreBlobsThanItHoldsAllocatesNothingForThem)
{
    const MemoryPackage package = TwoVolumes();
    std::vector<std::byte> table = EncodePackageTable(package.Table());
    constexpr std::size_t kHashChunkBytes = sizeof(ChunkHeader) + sizeof(std::uint64_t);
    const std::span<std::byte> covered = std::span(table).first(table.size() - kHashChunkBytes);
    const std::uint32_t count = std::numeric_limits<std::uint32_t>::max();
    std::memcpy(covered.data() + covered.size() - 4 * sizeof(PackageBlob) - sizeof(count), &count, sizeof(count));
    const std::uint64_t hash = HashBytes64(covered);
    std::memcpy(table.data() + table.size() - sizeof(hash), &hash, sizeof(hash));

    PackageTable read;
    std::string error;
    EXPECT_FALSE(DecodePackageTable(table, read, error));
    EXPECT_NE(error.find("malformed table of contents"), std::string::npos) << error;
    EXPECT_EQ(read.Blobs.capacity(), 0u);
}

TEST(PackageReader, RefusesATableWhoseBlobsAreNotInTheFiles)
{
    constexpr std::uint64_t kHighest = std::numeric_limits<std::uint64_t>::max();
    struct Case
    {
        std::string_view Name;
        std::function<void(PackageTable&)> Damage;
        std::string_view Why;
    };
    // Blob 1 is stored raw and blob 2 compressed.
    const std::vector<Case> cases{
        { "offset past the end", [](PackageTable& t) { t.Blobs[1].Offset = 1u << 30; }, "outside its volume" },
        { "highest offset", [](PackageTable& t) { t.Blobs[1].Offset = kHighest; }, "outside its volume" },
        { "offset in the header", [](PackageTable& t) { t.Blobs[0].Offset = 4; }, "outside its volume" },
        { "offset over the blob before", [](PackageTable& t) { t.Blobs[1].Offset = t.Blobs[0].Offset; },
          "outside its volume" },
        { "size into the table", [](PackageTable& t) { t.Blobs[1].StoredSize += 64; t.Blobs[1].RawSize += 64; },
          "outside its volume" },
        { "offset and size that wrap", [](PackageTable& t) { t.Blobs[1].StoredSize = kHighest - 8; },
          "outside its volume" },
        { "raw blob of two sizes", [](PackageTable& t) { t.Blobs[1].RawSize += 1; }, "two sizes" },
        { "compressed to no less", [](PackageTable& t) { t.Blobs[2].RawSize = t.Blobs[2].StoredSize; },
          "no smaller" },
        { "codec of a later build", [](PackageTable& t) { t.Blobs[2].Codec = static_cast<PackageCodec>(2); },
          "stored in a way" },
        { "volume left out", [](PackageTable& t) { t.Blobs[3].Volume = 3; }, "out of order" },
        { "volumes backwards", [](PackageTable& t) { t.Blobs[1].Volume = 1; t.Blobs[2].Volume = 0; }, "out of order" },
        { "volume that is not there", [](PackageTable& t) { t.Blobs[3].Volume = 2; }, "volume 2 of the package could not be opened" },
        { "asset with no such blob", [](PackageTable& t) { t.Entries[0].Blob = "4"; }, "no blob for 'asset://0'" },
        { "asset with another's blob", [](PackageTable& t) { t.Entries[0].Blob = "1"; }, "wrong blob for 'asset://0'" },
        { "asset with a file for a blob", [](PackageTable& t) { t.Entries[1].Blob = "levels/a"; }, "no blob for 'asset://1'" },
        { "asset with part of a number", [](PackageTable& t) { t.Entries[1].Blob = "1x"; }, "no blob for 'asset://1'" },
        { "asset with nothing for a blob", [](PackageTable& t) { t.Entries[1].Blob.clear(); }, "no blob for 'asset://1'" },
    };
    for (const Case& damaged : cases)
    {
        MemoryPackage package = TwoVolumes();
        PackageTable table = package.Table();
        damaged.Damage(table);
        package.Replace(table);
        const std::string why = WhyRefused(package);
        EXPECT_NE(why.find(damaged.Why), std::string::npos) << damaged.Name << ": " << why;
    }
}

TEST(PackageReader, ReadsNoMoreThanABlobSaysItIs)
{
    for (const std::uint64_t said : { std::uint64_t{ 2999 }, std::uint64_t{ 3001 } })
    {
        MemoryPackage package = TwoVolumes();
        PackageTable table = package.Table();
        ASSERT_EQ(table.Blobs[0].RawSize, 3000u);
        table.Blobs[0].RawSize = said;
        package.Replace(table);
        EXPECT_NE(WhyUnread(package, PackageBlobId{ 0 }).find("damaged"), std::string::npos) << said;
    }
}

TEST(PackageReader, RefusesABlobPastTheLimitAndReadsTheOthers)
{
    MemoryPackage package = TwoVolumes();
    PackageTable table = package.Table();
    table.Blobs[0].RawSize = kMaxPackagedAssetBytes + 1;
    package.Replace(table);
    EXPECT_NE(WhyUnread(package, PackageBlobId{ 0 }).find("may be 268435456"), std::string::npos);

    std::string error;
    std::vector<std::byte> read;
    EXPECT_TRUE(package.Open(error)->Read(PackageBlobId{ 1 }, read, error)) << error;
}

TEST(PackageReader, ReadsWhatTheOtherGroupsHold)
{
    MemoryPackage package = TwoVolumes();
    PackageTable table = package.Table();
    table.OtherGroups = { { .Group = "client", .Entries = { { .Path = "asset://p.png", .Type = AssetType::Texture } } },
                          { .Group = "sound", .Entries = {} } };
    package.Replace(table);
    std::string error;
    const std::shared_ptr<const PackageReader> reader = package.Open(error);
    ASSERT_NE(reader, nullptr) << error;
    EXPECT_EQ(reader->Entries().size(), kAssets.size());
    ASSERT_EQ(reader->OtherGroups().size(), 2u);
    EXPECT_EQ(reader->OtherGroups()[0].Group, "client");
    ASSERT_EQ(reader->OtherGroups()[0].Entries.size(), 1u);
    EXPECT_EQ(reader->OtherGroups()[0].Entries[0].Path, "asset://p.png");
}

TEST(PackageReader, RefusesEveryTruncationOfATableWithGroups)
{
    PackageTable table = TwoVolumes().Table();
    table.OtherGroups = { { .Group = "client", .Entries = { { .Path = "asset://p.png", .Type = AssetType::Texture } } } };
    const std::vector<std::byte> whole = EncodePackageTable(table);
    for (std::size_t kept = 0; kept < whole.size(); ++kept)
    {
        PackageTable read;
        std::string error;
        EXPECT_FALSE(DecodePackageTable(std::span(whole).first(kept), read, error)) << kept;
        EXPECT_FALSE(error.empty()) << kept;
    }
}

TEST(PackageReader, RefusesABlobItDoesNotHave)
{
    EXPECT_NE(WhyUnread(TwoVolumes(), PackageBlobId{ 4 }).find("no blob 4"), std::string::npos);
}

TEST(PackageReader, RefusesVolumesOfTwoBuilds)
{
    MemoryPackage package = TwoVolumes();
    package.Volumes[1] = Packaged({ { AssetOf("asset://0", {}) }, { AssetOf("asset://2", NoiseBytes(900, 2)) } }, 1).Volumes[1];
    EXPECT_NE(WhyRefused(package).find("volume 1 of the package is not from the same build"), std::string::npos);
}

TEST(PackageReader, SaysWhichVolumeIsMissing)
{
    MemoryPackage package = TwoVolumes();
    package.Volumes.pop_back();
    EXPECT_NE(WhyRefused(package).find("volume 1 of the package could not be opened"), std::string::npos);
    package.Volumes.clear();
    EXPECT_NE(WhyRefused(package).find("the package could not be opened"), std::string::npos);
}

TEST(PackageReader, RefusesALaterVolumeAsTheFirst)
{
    MemoryPackage package = TwoVolumes();
    package.Volumes.erase(package.Volumes.begin());
    EXPECT_NE(WhyRefused(package).find("later volume"), std::string::npos);
}

TEST(PackageReader, SaysAnotherVersionIsAnotherVersion)
{
    MemoryPackage package = TwoVolumes();
    package.Volumes[0][4] = std::byte{ 9 };
    EXPECT_NE(WhyRefused(package).find("package version 9"), std::string::npos);
}

TEST(PackageReader, SeveralThreadsReadOnePackageAtOnce)
{
    std::string error;
    const std::shared_ptr<const PackageReader> reader = TwoVolumes().Open(error);
    ASSERT_NE(reader, nullptr) << error;
    std::vector<int> right(4, 0);
    {
        std::vector<std::jthread> threads;
        for (int& count : right)
            threads.emplace_back([&reader, &count] {
                std::vector<std::byte> read;
                std::string why;
                for (std::uint32_t i = 0; i < 400; ++i)
                    count += reader->Read(PackageBlobId{ i % 4 }, read, why) && read == kAssets[i % 4] ? 1 : 0;
            });
    }
    EXPECT_EQ(right, std::vector<int>(4, 400));
}
