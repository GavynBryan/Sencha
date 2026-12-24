#include <core/assets/ContentManifest.h>
#include <core/serialization/BinaryFormat.h>

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

namespace
{
    std::vector<ContentManifestEntry> TwoAssets()
    {
        return { { .Path = "asset://textures/wall.png",
                   .Type = AssetType::Texture,
                   .Id = AssetId{ 0xc1 },
                   .Overrides = AssetId{ 0xc0 },
                   .Format = { .Version = 1 },
                   .ContentHash = 0x1234567890abcdef,
                   .Blob = ".cooked/textures/wall.png.stex" },
                 { .Path = "asset://effects/burn.sdata",
                   .Type = AssetType::Data,
                   .Blob = "effects/burn.sdata",
                   .Data = { .Subtype = "effect.definition", .Abstract = true } } };
    }
}

TEST(ContentManifest, ReadsBackWhatWasWrittenByPath)
{
    const std::vector<ContentManifestEntry> written = TwoAssets();
    std::vector<ContentManifestEntry> read;
    std::string error;
    ASSERT_TRUE(DecodeContentManifest(EncodeContentManifest(written), read, &error)) << error;
    EXPECT_EQ(read, (std::vector<ContentManifestEntry>{ written[1], written[0] }));
}

TEST(ContentManifest, TheSameAssetsGiveTheSameBytesInAnyOrder)
{
    const std::vector<ContentManifestEntry> listed = TwoAssets();
    EXPECT_EQ(EncodeContentManifest({ listed[0], listed[1] }), EncodeContentManifest({ listed[1], listed[0] }));
}

TEST(ContentManifest, RefusesEveryTruncationAndEveryChangedByte)
{
    const std::vector<std::byte> whole = EncodeContentManifest(TwoAssets());
    std::vector<ContentManifestEntry> read;
    std::string error;
    for (std::size_t size = 0; size < whole.size(); ++size)
    {
        error.clear();
        EXPECT_FALSE(DecodeContentManifest(std::span(whole).first(size), read, &error)) << size;
        EXPECT_FALSE(error.empty()) << size;
        EXPECT_TRUE(read.empty()) << size;
    }
    for (std::size_t at = 0; at < whole.size(); ++at)
    {
        std::vector<std::byte> changed = whole;
        changed[at] ^= std::byte{ 0x40 };
        EXPECT_FALSE(DecodeContentManifest(changed, read, &error)) << at;
    }
}

TEST(ContentManifest, RefusesAKindNoAssetHas)
{
    std::vector<ContentManifestEntry> listed = TwoAssets();
    std::vector<ContentManifestEntry> read;
    std::string error;
    for (const std::uint16_t number : { std::uint16_t{ 7 }, std::uint16_t{ 0xffff } })
    {
        listed[0].Type = static_cast<AssetType>(number);
        EXPECT_FALSE(DecodeContentManifest(EncodeContentManifest(listed), read, &error)) << number;
        EXPECT_TRUE(read.empty()) << number;
    }
}

TEST(ContentManifest, OneOfAnotherVersionSaysToCookAgain)
{
    std::vector<std::byte> bytes = EncodeContentManifest(TwoAssets());
    BinaryHeader header;
    std::memcpy(&header, bytes.data(), sizeof(header));
    ++header.Version;
    std::memcpy(bytes.data(), &header, sizeof(header));
    std::vector<ContentManifestEntry> read;
    std::string error;
    EXPECT_FALSE(DecodeContentManifest(bytes, read, &error));
    EXPECT_NE(error.find("cook the content again"), std::string::npos) << error;
}

TEST(AssetFormatRange, ReadsWhatItCoversAndWhatStatesNoVersion)
{
    constexpr AssetFormatRange clips{ .Oldest = 1, .Newest = 3 };
    EXPECT_TRUE(clips.Reads({ .Version = 1 }));
    EXPECT_TRUE(clips.Reads({ .Version = 3 }));
    EXPECT_FALSE(clips.Reads({ .Version = 4 }));
    EXPECT_TRUE(clips.Reads({}));
    constexpr AssetFormatRange shapes = AssetFormatRange::Only(1, 0x50200);
    EXPECT_TRUE(shapes.Reads({ .Version = 1, .Library = 0x50200 }));
    EXPECT_FALSE(shapes.Reads({ .Version = 1, .Library = 0x50300 }));
    EXPECT_TRUE(AssetFormatRange{}.Reads({ .Version = 77 }));
}
