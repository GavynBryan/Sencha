#include <assets/runtime/ContentMount.h>

#include <assets/runtime/ContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetKindRegistry.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>

#include <format>
#include <optional>
#include <utility>

namespace
{
    // What a package of one group says of an asset in another's.
    class ContentOfAnotherGroup final : public IAssetContent
    {
    public:
        explicit ContentOfAnotherGroup(std::string group)
            : Group(std::move(group))
        {
        }

        [[nodiscard]] bool Read(std::vector<std::byte>&, std::string& error) const override
        {
            error = std::format("it is in the package group '{}', which is not mounted", Group);
            return false;
        }

    private:
        std::string Group;
    };

    AssetRecord RecordOf(ContentManifestEntry entry, std::shared_ptr<const IAssetContent> content, ContentMountId mount)
    {
        AssetRecord record;
        record.Type = entry.Type;
        record.SourceKind = AssetSourceKind::File;
        record.Path = std::move(entry.Path);
        record.Content = std::move(content);
        record.Id = entry.Id;
        record.ContentHash = entry.ContentHash;
        record.Mount = mount;
        record.Overrides = entry.Overrides;
        record.Data = std::move(entry.Data);
        return record;
    }
}

ContentMountResult MountContentRoot(const std::filesystem::path& root, RuntimeAssets& assets)
{
    return MountContentRoot(root, assets.Registry, assets.Assets.Kinds(), assets.Logging);
}

ContentMountResult MountContentRoot(const std::filesystem::path& root, AssetRegistry& registry,
                                    const AssetKindRegistry& kinds, LoggingProvider& logging)
{
    Logger& log = logging.GetLogger<ContentMountResult>();
    const std::optional<ContentMountId> mount = registry.AddMount(root);
    ContentMountResult result;
    ContentRootAssets assets;
    if (mount)
        assets = ReadContentRoot(root, result.Error);
    else
        result.Error = std::format("{} content roots are mounted, and no more can be", kMaxContentMounts);
    if (!result.Error.empty())
    {
        log.Error("cannot mount '{}': {}", root.generic_string(), result.Error);
        return result;
    }

    for (const PackageGroupListing& other : assets.OtherGroups)
        for (const ContentManifestEntry& entry : other.Entries)
            if (kinds.Find(entry.Type) != nullptr)
                (void)registry.RegisterListed(RecordOf(entry, std::make_shared<ContentOfAnotherGroup>(other.Group), *mount));

    for (ContentRootAsset& asset : assets.Held)
    {
        const AssetKindRegistration* kind = kinds.Find(asset.Entry.Type);
        if (kind == nullptr)
            continue;
        const std::string path = asset.Entry.Path;
        const bool readable = kind->Reads.Reads(asset.Entry.Format);
        if (!registry.RegisterOrUpdate(RecordOf(std::move(asset.Entry), std::move(asset.Content), *mount)))
            continue;
        ++result.Assets;
        if (!readable)
            result.Unreadable.push_back(path);
    }
    if (!result.Unreadable.empty())
        log.Error("'{}' has {} assets in a format this build does not read, '{}' first; cook the project again",
                  root.generic_string(), result.Unreadable.size(), result.Unreadable.front());
    log.Info("mounted '{}' ({} assets{})", root.generic_string(), result.Assets,
             assets.Build.empty() ? std::string{} : ", build " + assets.Build);
    return result;
}
