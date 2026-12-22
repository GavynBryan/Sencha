#include <core/assets/AssetCatalog.h>

AssetCatalog::AssetCatalog(const AssetCatalog& other)
    : RecordsByPath(other.RecordsByPath)
    , Replaced(other.Replaced)
    , FormerIds(other.FormerIds)
{
    RecordsById.reserve(RecordsByPath.size());
    for (const auto& [path, record] : RecordsByPath)
        RecordsById.emplace(record.Id, &record);
}

const AssetRecord* AssetCatalog::FindByPath(std::string_view path) const
{
    auto it = RecordsByPath.find(std::string(path));
    return it == RecordsByPath.end() ? nullptr : &it->second;
}

const AssetRecord* AssetCatalog::FindById(AssetId id) const
{
    auto it = RecordsById.find(id);
    return it == RecordsById.end() ? nullptr : it->second;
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
    if (const AssetRecord* held = FindByPath(path); held != nullptr)
        holders.push_back(held);
    if (const auto replaced = Replaced.find(std::string(path)); replaced != Replaced.end())
        for (auto record = replaced->second.rbegin(); record != replaced->second.rend(); ++record)
            holders.push_back(&*record);
    return holders;
}
