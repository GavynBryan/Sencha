#include <assets/runtime/ContentMount.h>

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/Logger.h>
#include <world/scene/SmapFormat.h>

#include <string>

ContentRootPaths ResolveContentRoot(const std::filesystem::path& root)
{
    return ContentRootPaths{
        .Authored = root,
        .Cooked = root / kCookedCacheDirName,
    };
}

void ScanContentRoot(const ContentRootPaths& root, RuntimeAssets& assets)
{
    ScanAssetsDirectory(
        root.Authored.string(), assets.Registry, assets.Assets.Kinds());
    ScanAssetsDirectory(
        root.Cooked.string(), assets.Registry, assets.Assets.Kinds());
}

void RegisterCookedContent(const ContentRootPaths& root, RuntimeAssets& assets)
{
    RegisterCookedAssets(root.Authored.string(), assets.Registry);
}

void MountContentRoot(const ContentRootPaths& root, RuntimeAssets& assets)
{
    ScanContentRoot(root, assets);
    RegisterCookedContent(root, assets);
}

void MountCookedFile(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& file)
{
    std::error_code ec;
    const std::filesystem::path relative = std::filesystem::relative(file, root.Cooked, ec);
    if (ec || relative.empty())
        return; // the cache went away under the cook: nothing to resolve
    const std::string path = AssetPathOf(relative.generic_string());
    const AssetRecord* record = assets.Registry.FindByPath(path);
    if (record == nullptr)
    {
        (void)RegisterAssetFile(path, file, assets.Registry, assets.Assets.Kinds());
        return;
    }
    if (!assets.Assets.IsResident(path, record->Type))
        return;
    if (IAssetStager* stager = assets.Assets.LoaderFor(record->Type); stager != nullptr)
        (void)assets.Assets.Reload(
            stager->LoadStaged(*record, assets.Assets.DefaultSource(), *assets.Assets.PathsById()));
}

void MountCookedScene(const ContentRootPaths& root, RuntimeAssets& assets, const std::filesystem::path& scene)
{
    SmapContents named;
    if (ReadSmapMetadataFile(scene, named))
    {
        for (const SmapDependency& dependency : named.Dependencies)
        {
            const std::filesystem::path file = root.Cooked / ContentRelativePath(dependency.Path);
            std::error_code ec;
            if (std::filesystem::is_regular_file(file, ec))
                MountCookedFile(root, assets, file);
        }
    }
    MountCookedFile(root, assets, scene);
}
