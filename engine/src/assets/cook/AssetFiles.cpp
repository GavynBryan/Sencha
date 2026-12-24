#include <assets/cook/AssetFiles.h>

#include <assets/audio_clip/AudioClipFormat.h>
#include <assets/data/DataAssetHeader.h>
#include <core/assets/AssetIdentity.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/LooseFile.h>
#include <core/hash/ContentHash.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonValue.h>
#include <core/serialization/BinaryFormat.h>
#include <physics/CollisionFile.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    constexpr std::size_t kFormatBytes = std::max(sizeof(SclipFileHeader), kCollisionBackendBytes);

    std::uint32_t DocumentVersion(std::string_view json)
    {
        const std::optional<JsonValue> root = JsonParse(json);
        const JsonValue* version = root && root->IsObject() ? root->Find("version") : nullptr;
        return version != nullptr && version->IsNumber() ? static_cast<std::uint32_t>(version->AsNumber()) : 0;
    }

    std::uint32_t HeaderVersion(std::span<const std::byte> bytes)
    {
        BinaryHeader header;
        if (bytes.size() >= sizeof(header))
            std::memcpy(&header, bytes.data(), sizeof(header));
        return header.Version;
    }

    AssetFormatVersion FormatVersionIn(AssetType type, std::span<const std::byte> bytes)
    {
        switch (type)
        {
        case AssetType::Material:
            return { .Version = DocumentVersion(BytesAsText(bytes)) };
        case AssetType::Collision:
            return { .Version = HeaderVersion(bytes), .Library = CollisionBackendIn(bytes) };
        case AssetType::Audio: // or an OGG, which states no version
            return { .Version = LooksLikeSclip(bytes.data(), bytes.size()) ? HeaderVersion(bytes) : 0 };
        case AssetType::CompressedAudio: // an OGG
        case AssetType::Data:            // versioned by each subtype
            return {};
        default:
            return { .Version = HeaderVersion(bytes) };
        }
    }
}

std::optional<AssetRecord> DescribeAssetFile(std::string assetPath, const std::filesystem::path& file,
                                             const AssetKindRegistry& kinds)
{
    const AssetType type = kinds.FindTypeByExtension(file.extension().generic_string());
    if (type == AssetType::Unknown)
        return std::nullopt;
    AssetRecord record;
    record.Type = type;
    record.SourceKind = AssetSourceKind::File;
    record.Path = std::move(assetPath);
    record.Content = LooseFile(file);
    record.Id = ReadStatedAssetId(file).value_or(AssetId{});
    std::vector<std::byte> bytes;
    if (!ReadFileBytes(file, bytes))
        return record;
    record.ContentHash = HashBytes64(bytes);
    if (type == AssetType::Data)
        record.Data = ReadDataAssetHeader(BytesAsText(bytes));
    return record;
}

bool RegisterAssetFile(std::string_view assetPath, const std::filesystem::path& file, AssetRegistry& registry,
                       const AssetKindRegistry& kinds)
{
    std::optional<AssetRecord> record = DescribeAssetFile(std::string(assetPath), file, kinds);
    if (!record.has_value() || record->ContentHash == 0)
        return false;
    record->Mount = registry.MountHolding(file);
    return registry.RegisterOrUpdate(*record);
}

AssetFormatVersion ReadFormatVersion(AssetType type, const std::filesystem::path& file)
{
    const std::size_t wanted = type == AssetType::Material ? std::numeric_limits<std::size_t>::max() : kFormatBytes;
    std::vector<std::byte> bytes;
    if (!ReadFilePrefix(file, [wanted](std::span<const std::byte>) { return wanted; }, bytes))
        return {};
    return FormatVersionIn(type, bytes);
}
