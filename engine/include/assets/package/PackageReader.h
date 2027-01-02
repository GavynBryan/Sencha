#pragma once

#include <assets/package/PackageFormat.h>
#include <core/io/ByteRange.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

// An open package. Opening checks that every blob lies where the files have bytes; what a
// blob's bytes are is checked as it is read.
class PackageReader
{
public:
    // The bytes of a volume, by its number. Null when there is none.
    using VolumeSource = std::function<std::shared_ptr<const IByteRange>(std::uint32_t)>;

    // Null, with why in `error`, when the volumes are not one whole package.
    [[nodiscard]] static std::shared_ptr<const PackageReader> Open(const VolumeSource& volumeAt, std::string& error);
    [[nodiscard]] static std::shared_ptr<const PackageReader> OpenFiles(const std::filesystem::path& first,
                                                                        std::string& error);

    [[nodiscard]] std::span<const ContentManifestEntry> Entries() const { return Table.Entries; }
    [[nodiscard]] std::span<const PackageGroupListing> OtherGroups() const { return Table.OtherGroups; }
    [[nodiscard]] const std::string& Build() const { return Table.Build; }

    // Called on any thread, and by several at once. False, with why in `error`, when the
    // bytes are not those that were packaged; `out` is then unspecified.
    [[nodiscard]] bool Read(PackageBlobId blob, std::vector<std::byte>& out, std::string& error) const;

private:
    PackageReader(PackageTable table, std::vector<std::shared_ptr<const IByteRange>> volumes);

    PackageTable Table;
    std::vector<std::shared_ptr<const IByteRange>> Volumes;
};
