#pragma once

#include <audio/AudioClip.h>
#include <audio/AudioClipHandle.h>
#include <core/assets/AssetCache.h>
#include <core/handle/Handle.h>
#include <core/handle/Owned.h>
#include <core/logging/LoggingProvider.h>

#include <cstdint>
#include <memory>
#include <string>

//=============================================================================
// AudioClipHandle
//
// Opaque generational handle returned by AudioClipCache. One of the engine's
// unified Handle<Tag> types.
//=============================================================================

//=============================================================================
// AudioClipEntry
//
// Internal slot type used by AssetCache. Lives outside AudioClipCache so it
// can be named in the base class template argument without a forward reference.
//=============================================================================
struct AudioClipEntry
{
    // Shared with whatever is still playing it, which may outlast the cache's entry by a fade.
    std::shared_ptr<const AudioClip> Clip;
    uint32_t    Generation = 0;
    uint32_t    RefCount   = 0;
    std::string PathKey;
};

class AudioClipCache;
using AudioClipCacheHandle = Owned<AudioClipHandle>;

//=============================================================================
// AudioClipCache
//
// Path-keyed, ref-counted cache for AudioClips. The cache performs no file
// IO (docs/assets/pipeline.md, Decision I — loaders receive bytes): decoded
// clips enter through Register(), which AudioClipAssetLoader's commit half
// and the procedural paths share. Acquire() only ever resolves entries that
// are already registered.
//
// Acquire() increments the refcount; Release() decrements it and frees the
// PCM data when it reaches zero. AcquireOwned() wraps the handle in an
// AudioClipCacheHandle that calls Release() automatically on destruction.
//=============================================================================
class AudioClipCache : public AssetCache<AudioClipCache, AudioClipHandle, AudioClipEntry, AssetType::Audio>
{
public:
    explicit AudioClipCache(LoggingProvider& logging);
    ~AudioClipCache() override;

    AudioClipCache(const AudioClipCache&) = delete;
    AudioClipCache& operator=(const AudioClipCache&) = delete;
    AudioClipCache(AudioClipCache&&) = delete;
    AudioClipCache& operator=(AudioClipCache&&) = delete;

    // Registers a decoded clip under `path` (refcount 1, owned by the
    // caller). If `path` is already registered, the existing entry gains a
    // reference and `clip` is discarded — first registration wins, the
    // dedup contract every cache shares.
    [[nodiscard]] AudioClipHandle Register(std::string_view path, AudioClip clip);

    // Resolves a registered path without taking a reference. Invalid handle
    // if the path is unknown.
    [[nodiscard]] AudioClipHandle Find(std::string_view path) const;

    [[nodiscard]] std::string_view GetName(AudioClipHandle handle) const;

    // Returns nullptr if the handle is invalid or has been released.
    [[nodiscard]] const AudioClip* Get(AudioClipHandle handle) const;
    [[nodiscard]] std::shared_ptr<const AudioClip> Share(AudioClipHandle handle) const;

private:
    friend class AssetCache<AudioClipCache, AudioClipHandle, AudioClipEntry, AssetType::Audio>;

    // AssetCache CRTP hooks.
    void OnFree(AudioClipEntry& entry);
    bool IsEntryLive(const AudioClipEntry& entry) const;

    Logger& Log;
};
