#include <audio/CompressedClipCache.h>

#include <utility>

CompressedClipCache::CompressedClipCache(LoggingProvider& logging)
    : Log(logging.GetLogger<CompressedClipCache>())
{
    ReserveNullSlot();
}

CompressedClipCache::~CompressedClipCache()
{
    FreeAllEntries();
}

CompressedClipHandle CompressedClipCache::Register(std::string_view path, CompressedClip clip)
{
    if (!clip.IsValid())
    {
        Log.Error("refusing to register invalid compressed clip '{}'", path);
        return {};
    }
    CompressedClipEntry entry{};
    entry.Clip = std::make_shared<const CompressedClip>(std::move(clip));
    return AllocNamedHandle(path, std::move(entry));
}

CompressedClipHandle CompressedClipCache::Find(std::string_view path) const
{
    return FindRegisteredHandle(path);
}

std::shared_ptr<const CompressedClip> CompressedClipCache::Share(CompressedClipHandle handle) const
{
    const CompressedClipEntry* entry = Resolve(handle);
    return entry != nullptr ? entry->Clip : nullptr;
}

void CompressedClipCache::OnFree(CompressedClipEntry& entry)
{
    entry.Clip.reset();
}

bool CompressedClipCache::IsEntryLive(const CompressedClipEntry& entry) const
{
    return entry.Clip != nullptr;
}
