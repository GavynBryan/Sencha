#pragma once

#include <core/assets/AssetCache.h>
#include <core/logging/Logger.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

template <typename Clip>
struct ClipCacheEntry
{
    // Shared with whatever is still playing it, which may outlast the cache's entry.
    std::shared_ptr<const Clip> Shared;
    std::uint32_t Generation = 0;
    std::uint32_t RefCount = 0;
    std::string PathKey;
};

// The recordings of one kind that are loaded, by path.
template <typename Clip, typename ClipHandle, AssetType Type>
class ClipCache : public AssetCache<ClipCache<Clip, ClipHandle, Type>, ClipHandle, ClipCacheEntry<Clip>, Type>
{
    using Entry = ClipCacheEntry<Clip>;
    using Base = AssetCache<ClipCache, ClipHandle, Entry, Type>;

public:
    ~ClipCache() override { this->FreeAllEntries(); }

    ClipCache(const ClipCache&) = delete;
    ClipCache& operator=(const ClipCache&) = delete;
    ClipCache(ClipCache&&) = delete;
    ClipCache& operator=(ClipCache&&) = delete;

    // One reference, the caller's. A path registered already keeps the clip it has.
    [[nodiscard]] ClipHandle Register(std::string_view path, Clip clip)
    {
        if (!clip.IsValid())
        {
            Log.Error("refusing to register invalid clip '{}'", path);
            return {};
        }
        Entry entry{};
        entry.Shared = std::make_shared<const Clip>(std::move(clip));
        return this->AllocNamedHandle(path, std::move(entry));
    }

    // Takes no reference. Invalid when the path is unknown.
    [[nodiscard]] ClipHandle Find(std::string_view path) const { return this->FindRegisteredHandle(path); }
    [[nodiscard]] std::string_view GetName(ClipHandle handle) const { return this->GetRegisteredPath(handle); }

    // Null once it is no longer loaded.
    [[nodiscard]] std::shared_ptr<const Clip> Share(ClipHandle handle) const
    {
        const Entry* entry = this->Resolve(handle);
        return entry != nullptr ? entry->Shared : nullptr;
    }
    [[nodiscard]] const Clip* Get(ClipHandle handle) const
    {
        const Entry* entry = this->Resolve(handle);
        return entry != nullptr ? entry->Shared.get() : nullptr;
    }

protected:
    explicit ClipCache(Logger& log)
        : Log(log)
    {
        this->ReserveNullSlot();
    }

private:
    friend Base;

    void OnFree(Entry& entry) { entry.Shared.reset(); }
    bool IsEntryLive(const Entry& entry) const { return entry.Shared != nullptr; }

    Logger& Log;
};
