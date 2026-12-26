#pragma once

#include <core/assets/AssetContent.h>
#include <core/assets/ContentManifest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct PackagedAsset
{
    // As the content root's manifest has it. The package gives it a blob of its own.
    ContentManifestEntry Entry;
    std::shared_ptr<const IAssetContent> Content;
};

// Assets loaded one after another, such as a zone's. A volume of the package ends only
// where one of these does.
using PackagedRun = std::vector<PackagedAsset>;

// Where a package's bytes go.
class IPackageOutput
{
public:
    virtual ~IPackageOutput() = default;

    // Adds to the end of a volume. Volumes begin in order from 0, and any that has begun
    // may be added to.
    [[nodiscard]] virtual bool Append(std::uint32_t volume, std::span<const std::byte> bytes) = 0;

    // The package is whole. Called once, last, and never for a package that failed. False,
    // with why in `error`, when it could not be put where it belongs.
    [[nodiscard]] virtual bool Finish(std::string& error) = 0;
};

struct PackageReport
{
    std::vector<std::uint64_t> VolumeSizes;
    std::size_t Assets = 0;
    // Fewer than the assets where several are the same bytes.
    std::size_t Blobs = 0;
    std::uint64_t RawBytes = 0;
    std::uint64_t StoredBytes = 0;
};

inline constexpr std::uint64_t kDefaultPackageVolumeBytes = 2ull * 1024 * 1024 * 1024;

// Writes one package, its blobs in the order of the runs; the same runs give the same bytes.
// Once a volume holds `volumeBytes`, the next run begins another. Nothing, with why in
// `error`, when an asset cannot be packaged or the output fails.
[[nodiscard]] std::optional<PackageReport> WritePackage(std::span<const PackagedRun> runs, std::uint64_t volumeBytes,
                                                        IPackageOutput& output, std::string& error);
