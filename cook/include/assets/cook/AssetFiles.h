#pragma once

#include <core/assets/AssetFormat.h>
#include <core/assets/AssetRecord.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

class AssetKindRegistry;
class AssetRegistry;

struct DescribedAssetFile
{
    // Its ContentHash is zero when the file could not be read.
    AssetRecord Record;
    AssetFormatVersion Format;
};

// `file` as an asset at `assetPath`. Nothing when no kind claims its extension.
[[nodiscard]] std::optional<DescribedAssetFile> DescribeAssetFile(std::string assetPath,
                                                                  const std::filesystem::path& file,
                                                                  const AssetKindRegistry& kinds);

// Registers one loose file in the mount that holds it, or registers it again after
// it changed. False when no kind claims it, it cannot be read or the registry refuses it.
bool RegisterAssetFile(std::string_view assetPath, const std::filesystem::path& file, AssetRegistry& registry,
                       const AssetKindRegistry& kinds);

// The format a cooked file of the kind says it is in, from its first bytes.
[[nodiscard]] AssetFormatVersion ReadFormatVersion(AssetType type, const std::filesystem::path& file);
