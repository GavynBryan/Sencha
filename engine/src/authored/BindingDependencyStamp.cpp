#include <authored/BindingDependencyStamp.h>

#include <assets/data/DataAssetCache.h>
#include <authored/WorldVocabulary.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <utility>

TagVocabularyStamp TagVocabularyStamp::Of(const GameplayTagRegistry& tags)
{
    return TagVocabularyStamp{ tags.Size() };
}

bool TagVocabularyStamp::Matches(const GameplayTagRegistry& tags) const
{
    return Count == tags.Size();
}

DataAssetStamp DataAssetStamp::Of(const DataAssetCache& cache, DataAssetHandle asset)
{
    return DataAssetStamp{ asset, cache.GetReloadVersion(asset) };
}

bool DataAssetStamp::Matches(const DataAssetCache& cache) const
{
    return ReloadVersion == cache.GetReloadVersion(Asset);
}

VocabularyStamp VocabularyStamp::Of(const World& world)
{
    VocabularyStamp stamp;
    if (const VerbRegistry* verbs = FindVerbRegistry(world))
        stamp.Verbs = CatalogStamp::Of(*verbs);
    if (const AuthoredQueryRegistry* queries = FindAuthoredQueryRegistry(world))
        stamp.Queries = CatalogStamp::Of(*queries);
    if (const AuthoredEventRegistry* events = FindAuthoredEventRegistry(world))
        stamp.Events = CatalogStamp::Of(*events);
    if (const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
        stamp.Tags = TagVocabularyStamp::Of(*tags);
    return stamp;
}

void DataAssetStamps::Take(const DataAssetCache* cache, std::vector<std::string> paths)
{
    Paths = std::move(paths);
    Stamps.clear();
    for (const std::string& path : Paths)
        Stamps.push_back(cache != nullptr ? DataAssetStamp::Of(*cache, cache->Find(path)) : DataAssetStamp{});
}

bool DataAssetStamps::Match(const DataAssetCache* cache) const
{
    if (cache == nullptr)
        return std::ranges::none_of(Stamps, [](const DataAssetStamp& stamp) { return stamp.Asset.IsValid(); });
    for (std::size_t i = 0; i < Stamps.size(); ++i)
        if (Stamps[i].Asset.IsValid() ? !Stamps[i].Matches(*cache) : cache->Find(Paths[i]).IsValid())
            return false;
    return true;
}
