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

// A package written to its files. A volume that comes out as it already stands on the disk
// is left alone; the others wait beside theirs until the package is published.
class PackageFileOutput final : public IPackageOutput
{
public:
    explicit PackageFileOutput(std::filesystem::path first);

    [[nodiscard]] bool Append(std::uint32_t volume, std::span<const std::byte> bytes) override;

    // Puts the volumes in place, the first last, and removes those the package no longer
    // has. False, with why in `error`, when it could not. Stopped part way, it can leave
    // volumes of two builds, which do not open.
    [[nodiscard]] bool Publish(std::string& error);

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
        // Null when there is no such file yet.
        std::shared_ptr<const IByteRange> Standing;
        // How much of the standing file the bytes so far are the same as.
        std::uint64_t Matched = 0;
        // From the first difference on.
        std::optional<StagedFile> Staged;
    };

    std::filesystem::path First;
    std::vector<Volume> Volumes;
};
