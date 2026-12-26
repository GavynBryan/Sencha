#pragma once

#include <assets/package/PackageWriter.h>
#include <core/io/ByteRange.h>
#include <core/io/StagedFile.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// A package written to its files. A volume that comes out the same as the file already on
// the disk leaves that file alone; the others are staged until the package is whole.
class PackageFileOutput final : public IPackageOutput
{
public:
    explicit PackageFileOutput(std::filesystem::path first);

    [[nodiscard]] bool Append(std::uint32_t volume, std::span<const std::byte> bytes) override;

    // Puts the volumes in place, the first last, and removes those the package no longer
    // has. Stopped part way, it can leave volumes of two builds, which do not open.
    [[nodiscard]] bool Finish(std::string& error) override;

private:
    class Volume
    {
    public:
        explicit Volume(std::filesystem::path file);

        [[nodiscard]] bool Append(std::span<const std::byte> bytes);
        [[nodiscard]] bool Publish();

    private:
        [[nodiscard]] bool StandsNext(std::span<const std::byte> bytes) const;
        [[nodiscard]] bool StageWhatMatched();

        std::filesystem::path File;
        // Null when no file there can be read, so there is nothing to keep.
        std::shared_ptr<const IByteRange> Standing;
        // How much of the standing file the bytes so far are the same as.
        std::uint64_t Matched = 0;
        // From the first difference on.
        std::optional<StagedFile> Staged;
    };

    [[nodiscard]] bool RemoveVolumesPast(std::uint32_t count, std::string& error) const;

    std::filesystem::path First;
    std::vector<Volume> Volumes;
};
