#pragma once

#include <core/assets/AssetFormat.h>
#include <core/assets/AssetRecord.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

class AssetKindRegistry;
class AssetRegistry;

// `file` as an asset at `assetPath`: its kind by extension, the id it states, its
// hash and what it says of itself. Nothing when no kind claims it. A file that
// cannot be read has no hash.
[[nodiscard]] std::optional<AssetRecord> DescribeAssetFile(std::string assetPath, const std::filesystem::path& file,
                                                           const AssetKindRegistry& kinds);

// Registers one loose file in the mount that holds it, or registers it again after
// it changed. False when no kind claims it, it cannot be read or the registry refuses it.
bool RegisterAssetFile(std::string_view assetPath, const std::filesystem::path& file, AssetRegistry& registry,
                       const AssetKindRegistry& kinds);

// The format a file of the kind says it is in.
[[nodiscard]] AssetFormatVersion ReadFormatVersion(AssetType type, const std::filesystem::path& file);
