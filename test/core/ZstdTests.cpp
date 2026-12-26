#include <core/compression/Zstd.h>

#include <gtest/gtest.h>

#include <string_view>

namespace
{
    std::vector<std::byte> Bytes(std::string_view text)
    {
        const std::span<const std::byte> bytes = std::as_bytes(std::span(text.data(), text.size()));
        return { bytes.begin(), bytes.end() };
    }

    const std::vector<std::byte> kRaw = Bytes("the same words, the same words, the same words, the same words");
}

TEST(Zstd, WhatIsCompressedReadsBackSmaller)
{
    const std::vector<std::byte> stored = ZstdCompress(kRaw, 9);
    EXPECT_LT(stored.size(), kRaw.size());
    std::vector<std::byte> read(kRaw.size());
    EXPECT_TRUE(ZstdDecompress(stored, read));
    EXPECT_EQ(read, kRaw);
}

TEST(Zstd, NothingCompressesToAFrameOfNothing)
{
    const std::vector<std::byte> stored = ZstdCompress({}, 9);
    EXPECT_FALSE(stored.empty());
    EXPECT_TRUE(ZstdDecompress(stored, {}));
    EXPECT_FALSE(ZstdDecompress({}, {}));
}

TEST(Zstd, RefusesAFrameOfAnotherSizeThanAskedFor)
{
    const std::vector<std::byte> stored = ZstdCompress(kRaw, 9);
    std::vector<std::byte> shorter(kRaw.size() - 1);
    EXPECT_FALSE(ZstdDecompress(stored, shorter));
    std::vector<std::byte> longer(kRaw.size() + 1);
    EXPECT_FALSE(ZstdDecompress(stored, longer));
}

TEST(Zstd, RefusesEveryTruncation)
{
    const std::vector<std::byte> stored = ZstdCompress(kRaw, 9);
    std::vector<std::byte> read(kRaw.size());
    for (std::size_t size = 0; size < stored.size(); ++size)
        EXPECT_FALSE(ZstdDecompress(std::span(stored).first(size), read)) << size;
}

TEST(Zstd, RefusesAnythingAfterTheFrame)
{
    const std::vector<std::byte> stored = ZstdCompress(kRaw, 9);
    std::vector<std::byte> twice = stored;
    twice.insert(twice.end(), stored.begin(), stored.end());
    std::vector<std::byte> read(kRaw.size() * 2);
    EXPECT_FALSE(ZstdDecompress(twice, read));

    std::vector<std::byte> trailing = stored;
    trailing.push_back(std::byte{});
    read.resize(kRaw.size());
    EXPECT_FALSE(ZstdDecompress(trailing, read));
}
