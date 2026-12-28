#include <core/assets/AssetCatalog.h>

AssetCatalog::AssetCatalog(const AssetCatalog& other)
    : RecordsByPath(other.RecordsByPath)
    , Replaced(other.Replaced)
    , OnlyListed(other.OnlyListed)
    , OnlyListedPaths(other.OnlyListedPaths)
    , FormerIds(other.FormerIds)
{
    RecordsById.reserve(RecordsByPath.size());
    for (const auto& [path, record] : RecordsByPath)
        RecordsById.emplace(record.Id, &record);
}

const AssetRecord* AssetCatalog::FindByPath(std::string_view path) const
{
    const std::string key(path);
    if (const auto held = RecordsByPath.find(key); held != RecordsByPath.end())
        return &held->second;
    const auto listed = OnlyListed.find(key);
    return listed != OnlyListed.end() ? &listed->second : nullptr;
}

const AssetRecord* AssetCatalog::FindById(AssetId id) const
{
    if (const auto held = RecordsById.find(id); held != RecordsById.end())
        return held->second;
    const auto listed = OnlyListedPaths.find(id);
    return listed != OnlyListedPaths.end() ? FindByPath(listed->second) : nullptr;
}

const AssetRecord* AssetCatalog::Find(const AssetRef& ref) const
{
    if (const AssetRecord* byId = ref.Id.IsValid() ? FindById(ref.Id) : nullptr)
        return byId;
    if (ref.Path.empty())
        return nullptr;
    if (const AssetRecord* byPath = FindByPath(ref.Path))
        return byPath;
    const auto former = FormerIds.find(ref.Path);
    return former != FormerIds.end() ? FindById(former->second) : nullptr;
}

std::vector<const AssetRecord*> AssetCatalog::HoldersOf(std::string_view path) const
{
    std::vector<const AssetRecord*> holders;
    const std::string key(path);
    if (const auto held = RecordsByPath.find(key); held != RecordsByPath.end())
        holders.push_back(&held->second);
    if (const auto replaced = Replaced.find(key); replaced != Replaced.end())
        for (auto record = replaced->second.rbegin(); record != replaced->second.rend(); ++record)
            holders.push_back(&*record);
    return holders;
}
