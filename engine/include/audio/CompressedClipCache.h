#pragma once

#include <audio/CompressedClip.h>
#include <core/assets/AssetCache.h>
#include <core/logging/LoggingProvider.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

struct CompressedClipEntry
{
    // Shared with whatever is still playing it, which may outlast the cache's entry.
    std::shared_ptr<const CompressedClip> Clip;
    std::uint32_t Generation = 0;
    std::uint32_t RefCount = 0;
    std::string PathKey;
};

// The compressed recordings that are loaded, by path.
class CompressedClipCache
    : public AssetCache<CompressedClipCache, CompressedClipHandle, CompressedClipEntry, AssetType::CompressedAudio>
{
public:
    explicit CompressedClipCache(LoggingProvider& logging);
    ~CompressedClipCache() override;

    CompressedClipCache(const CompressedClipCache&) = delete;
    CompressedClipCache& operator=(const CompressedClipCache&) = delete;
    CompressedClipCache(CompressedClipCache&&) = delete;
    CompressedClipCache& operator=(CompressedClipCache&&) = delete;

    // One reference, the caller's. A path registered already keeps the clip it has.
    [[nodiscard]] CompressedClipHandle Register(std::string_view path, CompressedClip clip);
    [[nodiscard]] CompressedClipHandle Find(std::string_view path) const;
    // Null when it is not loaded.
    [[nodiscard]] std::shared_ptr<const CompressedClip> Share(CompressedClipHandle handle) const;

private:
    friend class AssetCache<CompressedClipCache, CompressedClipHandle, CompressedClipEntry, AssetType::CompressedAudio>;

    void OnFree(CompressedClipEntry& entry);
    bool IsEntryLive(const CompressedClipEntry& entry) const;

    Logger& Log;
};
