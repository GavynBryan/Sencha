#pragma once

#include <assets/package/PackageFormat.h>
#include <assets/package/PackageReader.h>
#include <assets/package/PackageWriter.h>
#include <core/hash/ContentHash.h>
#include "MemoryContent.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

class MemoryRange final : public IByteRange
{
public:
    explicit MemoryRange(std::vector<std::byte> bytes)
        : Bytes(std::move(bytes))
    {
    }

    [[nodiscard]] std::uint64_t Size() const override { return Bytes.size(); }
    [[nodiscard]] bool ReadAt(std::uint64_t offset, std::span<std::byte> out) const override
    {
        if (out.empty())
            return true;
        if (offset > Bytes.size() || out.size() > Bytes.size() - offset)
            return false;
        std::memcpy(out.data(), Bytes.data() + offset, out.size());
        return true;
    }

private:
    std::vector<std::byte> Bytes;
};

// A package's volumes, held in memory.
class MemoryPackage final : public IPackageOutput
{
public:
    [[nodiscard]] bool Append(std::uint32_t volume, std::span<const std::byte> bytes) override
    {
        if (volume == Volumes.size())
            Volumes.emplace_back();
        Volumes.at(volume).insert(Volumes.at(volume).end(), bytes.begin(), bytes.end());
        return true;
    }

    [[nodiscard]] bool Finish(std::string&) override
    {
        ++TimesFinished;
        return true;
    }

    [[nodiscard]] std::shared_ptr<const PackageReader> Open(std::string& error) const
    {
        const auto volumeAt = [this](std::uint32_t volume) -> std::shared_ptr<const IByteRange> {
            return volume < Volumes.size() ? std::make_shared<MemoryRange>(Volumes[volume]) : nullptr;
        };
        return PackageReader::Open(volumeAt, error);
    }

    [[nodiscard]] PackageVolumeFooter FooterOf(std::size_t volume) const
    {
        PackageVolumeFooter footer;
        const std::vector<std::byte>& bytes = Volumes.at(volume);
        std::memcpy(&footer, bytes.data() + bytes.size() - sizeof(footer), sizeof(footer));
        return footer;
    }

    [[nodiscard]] PackageTable Table() const
    {
        const PackageVolumeFooter footer = FooterOf(0);
        PackageTable table;
        std::string error;
        EXPECT_TRUE(DecodePackageTable(std::span(Volumes.at(0)).subspan(footer.TableOffset, footer.TableSize), table, error))
            << error;
        return table;
    }

    // Puts `table` in place of the one there, with every hash made to agree with it.
    void Replace(const PackageTable& table)
    {
        for (std::uint32_t volume = 0; volume < Volumes.size(); ++volume)
        {
            PackageVolumeFooter footer = FooterOf(volume);
            const std::vector<std::byte> bytes = volume == 0 ? EncodePackageTable(table) : std::vector<std::byte>{};
            Volumes[volume].resize(footer.TableOffset);
            footer.TableSize = bytes.size();
            footer.BlobsHash = HashBytes64(std::as_bytes(PackageVolumeBlobs(table.Blobs, volume)));
            EXPECT_TRUE(Append(volume, bytes) && Append(volume, std::as_bytes(std::span(&footer, 1))));
        }
    }

    std::vector<std::vector<std::byte>> Volumes;
    int TimesFinished = 0;
};

// Bytes zstd cannot make smaller.
[[nodiscard]] inline std::vector<std::byte> NoiseBytes(std::size_t size, std::uint32_t seed)
{
    std::mt19937 random(seed);
    std::vector<std::byte> bytes(size);
    for (std::byte& byte : bytes)
        byte = static_cast<std::byte>(random());
    return bytes;
}

[[nodiscard]] inline std::vector<std::byte> RepeatedBytes(std::size_t size, char value)
{
    return std::vector<std::byte>(size, static_cast<std::byte>(value));
}

[[nodiscard]] inline ContentRootAsset AssetOf(std::string path, const std::vector<std::byte>& bytes)
{
    return { .Entry = { .Path = std::move(path),
                        .Type = AssetType::Data,
                        .Format = {},
                        .ContentHash = HashBytes64(bytes),
                        .Blob = "a/file/of/the/loose/root" },
             .Content = MemoryContent(bytes) };
}

[[nodiscard]] inline MemoryPackage Packaged(const std::vector<PackagedRun>& runs,
                                            std::uint64_t volumeBytes = kDefaultPackageVolumeBytes)
{
    MemoryPackage package;
    std::string error;
    EXPECT_TRUE(WritePackage({ .Runs = runs }, volumeBytes, package, error)) << error;
    return package;
}
