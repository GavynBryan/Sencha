#include <assets/runtime/ContentRoot.h>

#include <assets/package/PackageReader.h>
#include <core/assets/ContentFolder.h>
#include <core/assets/LooseFile.h>
#include <core/io/FileBytes.h>

#include <cstddef>
#include <optional>
#include <system_error>
#include <utility>

namespace
{
    class PackagedContent final : public IAssetContent
    {
    public:
        PackagedContent(std::shared_ptr<const PackageReader> package, PackageBlobId blob)
            : Package(std::move(package))
            , Blob(blob)
        {
        }

        [[nodiscard]] bool Read(std::vector<std::byte>& out, std::string& error) const override
        {
            return Package->Read(Blob, out, error);
        }

    private:
        std::shared_ptr<const PackageReader> Package;
        PackageBlobId Blob;
    };

    ContentRootAssets ReadLooseRoot(const std::filesystem::path& root, std::string& error)
    {
        std::vector<ContentManifestEntry> entries;
        std::vector<std::byte> bytes;
        if (!ReadFileBytes(root / kCookedCacheDirName / kContentManifestFileName, bytes))
            error = "it has no content manifest; cook the project, or open it in Kyusu";
        else
            (void)DecodeContentManifest(bytes, entries, &error);

        ContentRootAssets assets;
        assets.Held.reserve(entries.size());
        for (ContentManifestEntry& entry : entries)
        {
            std::shared_ptr<const IAssetContent> file = LooseFile(root / entry.Blob);
            assets.Held.push_back({ .Entry = std::move(entry), .Content = std::move(file) });
        }
        return assets;
    }

    ContentRootAssets ReadPackage(const std::filesystem::path& file, std::string& error)
    {
        ContentRootAssets assets;
        const std::shared_ptr<const PackageReader> package = PackageReader::OpenFiles(file, error);
        if (package == nullptr)
            return assets;
        for (const ContentManifestEntry& entry : package->Entries())
            assets.Held.push_back(
                { .Entry = entry,
                  .Content = std::make_shared<PackagedContent>(package, PackageBlobOf(entry).value()) });
        assets.OtherGroups.assign(package->OtherGroups().begin(), package->OtherGroups().end());
        assets.Build = package->Build();
        return assets;
    }
}

bool IsPackageFile(const std::filesystem::path& root)
{
    return root.extension() == kPackageExtension;
}

bool ContentRootExists(const std::filesystem::path& root)
{
    std::error_code unreadable;
    return IsPackageFile(root) ? std::filesystem::is_regular_file(root, unreadable)
                               : std::filesystem::is_directory(root, unreadable);
}

ContentRootAssets ReadContentRoot(const std::filesystem::path& root, std::string& error)
{
    return IsPackageFile(root) ? ReadPackage(root, error) : ReadLooseRoot(root, error);
}
