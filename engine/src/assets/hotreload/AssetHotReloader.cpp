#include <assets/hotreload/AssetHotReloader.h>

#include <algorithm>

#include <assets/cook/AssetFiles.h>
#include <assets/cook/AssetImporter.h>
#include <assets/cook/ContentManifestCook.h>
#include <assets/cook/ImportOnDemand.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/ContentFolder.h>
#include <assets/runtime/AssetSystem.h>
#include <core/logging/LoggingProvider.h>
#include <jobs/AsyncTaskQueue.h>

#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <vector>

AssetHotReloader::AssetHotReloader(LoggingProvider& logging,
                                   AssetSystem& assets,
                                   AssetRegistry& registry,
                                   const AssetImporterRegistry& importers,
                                   AsyncTaskQueue& tasks,
                                   std::string assetsRoot)
    : Log(logging.GetLogger<AssetHotReloader>())
    , Logging(logging)
    , Assets(assets)
    , Registry(registry)
    , Importers(importers)
    , Tasks(tasks)
    , AssetsRoot(std::move(assetsRoot))
{
}

bool AssetHotReloader::ReloadDependents(std::string_view sourceRelPath)
{
    const std::filesystem::path indexPath =
        std::filesystem::path(AssetsRoot) / kCookedCacheDirName / kCookedCacheIndexFileName;
    std::error_code ec;
    if (!std::filesystem::exists(indexPath, ec))
        return false;

    CookedCacheIndex index;
    std::string error;
    if (!CookedCacheIndex::LoadFromFile(indexPath.generic_string(), index, &error))
        return false;

    // Collected before re-cooking any of them: a re-cook rewrites the index, and
    // walking a container while something else replaces it is the kind of bug
    // that only shows up when two documents share a stylesheet.
    std::set<std::string> dependents;
    for (const auto& [key, entry] : index.Entries())
    {
        const bool reads = std::any_of(entry.AdditionalSources.begin(),
                                       entry.AdditionalSources.end(),
            [&](const CookedAdditionalSource& extra) { return extra.RelPath == sourceRelPath; });
        if (reads)
            dependents.insert(key.Source);
    }

    if (dependents.empty())
        return false;

    for (const std::string& dependent : dependents)
    {
        Log.Info("'{}' changed; recooking '{}' which reads it",
                 sourceRelPath, dependent);
        ReloadSource(dependent);
    }
    return true;
}

void AssetHotReloader::ReloadSource(std::string_view sourceRelPath)
{
    // Authored runtime formats (.smat) have no importer: the edited file *is*
    // the asset (Decision B), so there is no cook step — its virtual path is
    // the registry path directly, and only the resident entry is swapped. Any
    // source whose extension no importer claims takes this path.
    const std::filesystem::path relPath{ std::string(sourceRelPath) };
    if (Importers.FindByExtension(relPath.extension().generic_string()) == nullptr)
    {
        const std::string virtualPath = AssetPathOf(sourceRelPath);
        if (!Registry.Contains(virtualPath))
        {
            // Not an asset itself, but possibly an input to one: a stylesheet a
            // UI document imports, an include a future shader pulls in. The cook
            // recorded which cooks read it, so this is a lookup rather than a
            // guess -- and without it, editing a shared stylesheet would watch
            // the file, notice the change, and do nothing.
            if (ReloadDependents(sourceRelPath))
                return;

            Log.Debug("edited source '{}' is not a registered asset",
                      sourceRelPath);
            return;
        }
        (void)RegisterAssetFile(virtualPath, std::filesystem::path(AssetsRoot) / relPath, Registry, Assets.Kinds());
        (void)RefreshContentManifest(AssetsRoot, Log);
        const AssetRecord* record = Registry.FindByPath(virtualPath);
        Registry.NoteContentChanged(record->Path);
        if (Assets.IsResident(record->Path, record->Type))
            StageReload(*record);
        ReloadComposedFrom(record->Path);
        return;
    }

    std::vector<std::string> artifactPaths;
    if (!ReimportOneSource(AssetsRoot, sourceRelPath, Importers, Logging, artifactPaths))
        return; // re-cook failed; the cook logged it, live assets untouched

    for (const std::string& path : artifactPaths)
    {
        const AssetRecord* record = Registry.FindByPath(path);
        if (record == nullptr)
            continue;
        Registry.NoteContentChanged(path);
        // Only resident assets need a live swap; for the rest the freshly
        // re-cooked bytes simply apply the next time they're loaded.
        if (!Assets.IsResident(path, record->Type))
            continue;
        StageReload(*record);
    }
}

void AssetHotReloader::ReloadComposedFrom(std::string_view path)
{
    for (const AssetKindRegistration& kind : Assets.Kinds().Entries())
    {
        if (!kind.ComposedFrom)
            continue;
        for (const std::string& dependent : kind.ComposedFrom(path))
        {
            const AssetRecord* record = Registry.FindByPath(dependent);
            if (record == nullptr || (HostHeld && HostHeld(*record)))
                continue;
            Log.Info("'{}' changed; reloading '{}' which is composed from it", path, dependent);
            StageReload(*record);
        }
    }
}

void AssetHotReloader::StageReload(const AssetRecord& record)
{
    const AssetKindRegistration* kind = Assets.Kinds().Find(record.Type);
    if (kind == nullptr || !kind->Reload)
    {
        Log.Debug("'{}' ({}) registers no reload operation",
                  record.Path, AssetTypeToString(record.Type));
        return;
    }
    Assets.StageReload(record, Tasks);
}
