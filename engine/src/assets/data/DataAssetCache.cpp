#include <assets/data/DataAssetCache.h>

#include <algorithm>
#include <utility>

DataAssetCache::DataAssetCache()
{
    ReserveNullSlot();
}

DataAssetCache::~DataAssetCache()
{
    FreeAllEntries();
}

DataAssetHandle DataAssetCache::Register(std::string_view path,
                                         std::string typeName,
                                         std::shared_ptr<const void> value,
                                         std::vector<AssetLease> dependencies,
                                         std::vector<std::string> sources)
{
    if (path.empty() || typeName.empty() || value == nullptr)
        return {};

    if (DataAssetHandle existing = FindRegisteredHandle(path, true); existing.IsValid())
        return existing;

    DataAssetEntry entry;
    entry.Value = std::move(value);
    entry.TypeName = std::move(typeName);
    entry.Dependencies = std::move(dependencies);
    entry.Sources = std::move(sources);
    entry.ReloadVersion = 1;
    entry.Alive = true;

    DataAssetHandle handle = AllocNamedHandle(path, std::move(entry));
    if (handle.IsValid())
    {
        ++LiveSubtypeCounts[std::string(GetSubtype(handle))];
        IndexSources(*Resolve(handle));
    }
    return handle;
}

bool DataAssetCache::ReloadInPlace(std::string_view path,
                                   std::string_view typeName,
                                   std::shared_ptr<const void> value,
                                   std::vector<AssetLease> dependencies,
                                   std::vector<std::string> sources)
{
    if (value == nullptr)
        return false;

    DataAssetEntry* entry = Resolve(FindRegisteredHandle(path));
    if (entry == nullptr || entry->TypeName != typeName)
        return false;

    entry->Value = std::move(value);
    // Swapped, so the old set is released when `dependencies` goes out of
    // scope, after the new one is already held.
    std::swap(entry->Dependencies, dependencies);
    UnindexSources(*entry);
    entry->Sources = std::move(sources);
    IndexSources(*entry);
    ++entry->ReloadVersion;
    if (entry->ReloadVersion == 0)
        entry->ReloadVersion = 1;
    return true;
}

DataAssetHandle DataAssetCache::Acquire(std::string_view path)
{
    return FindRegisteredHandle(path, true);
}

DataAssetCacheHandle DataAssetCache::AcquireOwned(std::string_view path)
{
    DataAssetHandle handle = Acquire(path);
    if (!handle.IsValid())
        return {};

    return DataAssetCacheHandle(this, handle, DataAssetCacheHandle::NoAttach);
}

DataAssetHandle DataAssetCache::Find(std::string_view path) const
{
    return FindRegisteredHandle(path);
}

const void* DataAssetCache::GetRaw(DataAssetHandle handle) const
{
    const DataAssetEntry* entry = Resolve(handle);
    return entry ? entry->Value.get() : nullptr;
}

std::shared_ptr<const void> DataAssetCache::GetShared(DataAssetHandle handle) const
{
    const DataAssetEntry* entry = Resolve(handle);
    return entry ? entry->Value : nullptr;
}

std::string_view DataAssetCache::GetSubtype(DataAssetHandle handle) const
{
    const DataAssetEntry* entry = Resolve(handle);
    return entry ? std::string_view(entry->TypeName) : std::string_view{};
}

uint64_t DataAssetCache::GetReloadVersion(DataAssetHandle handle) const
{
    const DataAssetEntry* entry = Resolve(handle);
    return entry ? entry->ReloadVersion : 0;
}

std::string_view DataAssetCache::GetName(DataAssetHandle handle) const
{
    return GetRegisteredPath(handle);
}

bool DataAssetCache::HasResidentSubtype(std::string_view typeName) const
{
    const auto it = LiveSubtypeCounts.find(std::string(typeName));
    return it != LiveSubtypeCounts.end() && it->second > 0;
}

std::span<const std::string> DataAssetCache::GetCompositionSources(DataAssetHandle handle) const
{
    const DataAssetEntry* entry = Resolve(handle);
    return entry != nullptr ? std::span<const std::string>(entry->Sources) : std::span<const std::string>{};
}

std::span<const AssetLease> DataAssetCache::DependenciesOf(DataAssetHandle handle) const
{
    const DataAssetEntry* entry = Resolve(handle);
    return entry != nullptr ? std::span<const AssetLease>(entry->Dependencies) : std::span<const AssetLease>{};
}

std::vector<std::string> DataAssetCache::ComposedFrom(std::string_view source) const
{
    const auto found = DependentsBySource.find(std::string(source));
    if (found == DependentsBySource.end())
        return {};
    std::vector<std::string> dependents = found->second;
    std::ranges::sort(dependents);
    return dependents;
}

void DataAssetCache::IndexSources(const DataAssetEntry& entry)
{
    for (const std::string& source : entry.Sources)
        DependentsBySource[source].push_back(entry.PathKey);
}

void DataAssetCache::UnindexSources(const DataAssetEntry& entry)
{
    for (const std::string& source : entry.Sources)
    {
        const auto found = DependentsBySource.find(source);
        if (found == DependentsBySource.end())
            continue;
        std::erase(found->second, entry.PathKey);
        if (found->second.empty())
            DependentsBySource.erase(found);
    }
}

void DataAssetCache::OnFree(DataAssetEntry& entry)
{
    UnindexSources(entry);
    entry.Sources.clear();
    auto it = LiveSubtypeCounts.find(entry.TypeName);
    if (it != LiveSubtypeCounts.end())
    {
        if (it->second > 1)
            --it->second;
        else
            LiveSubtypeCounts.erase(it);
    }

    // Released last, once this entry no longer reads as live: a dependency in
    // this cache frees through the same path, re-entrantly.
    std::vector<AssetLease> dependencies = std::move(entry.Dependencies);
    entry.Dependencies.clear();
    entry.Value.reset();
    entry.TypeName.clear();
    entry.ReloadVersion = 0;
    entry.Alive = false;
    dependencies.clear();
}

bool DataAssetCache::IsEntryLive(const DataAssetEntry& entry) const
{
    return entry.Alive;
}
