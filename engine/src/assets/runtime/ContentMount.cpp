#include <assets/runtime/ContentMount.h>

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/assets/ContentFolder.h>
#include <core/assets/ContentManifest.h>
#include <core/assets/LooseFile.h>
#include <core/io/FileBytes.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>

#include <format>
#include <optional>
#include <utility>

namespace
{
    std::vector<ContentManifestEntry> ReadManifest(const ContentRootPaths& root, std::string& error)
    {
        std::vector<ContentManifestEntry> entries;
        std::vector<std::byte> bytes;
        if (!ReadFileBytes(root.Cooked / kContentManifestFileName, bytes))
            error = "it has no content manifest; cook the project, or open it in Kyusu";
        else
            (void)DecodeContentManifest(bytes, entries, &error);
        return entries;
    }

    AssetRecord RecordOf(ContentManifestEntry entry, const ContentRootPaths& root, ContentMountId mount)
    {
        AssetRecord record;
        record.Type = entry.Type;
        record.SourceKind = AssetSourceKind::File;
        record.Path = std::move(entry.Path);
        record.Content = LooseFile(root.Authored / entry.Blob);
        record.Id = entry.Id;
        record.ContentHash = entry.ContentHash;
        record.Mount = mount;
        record.Overrides = entry.Overrides;
        record.Data = std::move(entry.Data);
        return record;
    }
}

ContentRootPaths ResolveContentRoot(const std::filesystem::path& root)
{
    return ContentRootPaths{
        .Authored = root,
        .Cooked = root / kCookedCacheDirName,
    };
}

ContentMountResult MountContentRoot(const ContentRootPaths& root, RuntimeAssets& assets)
{
    return MountContentRoot(root, assets.Registry, assets.Assets.Kinds(), assets.Logging);
}

ContentMountResult MountContentRoot(const ContentRootPaths& root, AssetRegistry& registry,
                                    const AssetKindRegistry& kinds, LoggingProvider& logging)
{
    Logger& log = logging.GetLogger<ContentManifestEntry>();
    const std::optional<ContentMountId> mount = registry.AddMount(root.Authored);
    ContentMountResult result;
    std::vector<ContentManifestEntry> entries;
    if (mount)
        entries = ReadManifest(root, result.Error);
    else
        result.Error = std::format("{} content roots are mounted, and no more can be", kMaxContentMounts);
    if (!result.Error.empty())
    {
        log.Error("cannot mount '{}': {}", root.Authored.generic_string(), result.Error);
        return result;
    }

    for (ContentManifestEntry& entry : entries)
    {
        const AssetKindRegistration* kind = kinds.Find(entry.Type);
        if (kind == nullptr)
            continue;
        const bool readable = kind->Reads.Reads(entry.Format);
        const std::string path = entry.Path;
        if (!registry.RegisterOrUpdate(RecordOf(std::move(entry), root, *mount)))
            continue;
        ++result.Assets;
        if (!readable)
            result.Unreadable.push_back(path);
    }
    if (!result.Unreadable.empty())
        log.Error("'{}' has {} assets in a format this build does not read, '{}' first; cook the project again",
                  root.Authored.generic_string(), result.Unreadable.size(), result.Unreadable.front());
    log.Info("mounted '{}' ({} assets)", root.Authored.generic_string(), result.Assets);
    return result;
}
