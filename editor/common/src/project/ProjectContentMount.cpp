#include "project/ProjectContentMount.h"

#include "project/Project.h"
#include "project/ProjectFileSteps.h"
#include "resources/EditorResources.h"

#include <assets/cook/AssetFiles.h>
#include <assets/cook/ContentImporters.h>
#include <assets/cook/ImportOnDemand.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/ContentRoot.h>
#include <assets/runtime/EngineContentRoot.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/LoggingProvider.h>

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace
{
// Cooks a folder's sources (hash-gated, so an unchanged source costs a lookup), which is
// what makes the Solid viewport WYSIWYG, then mounts it as a game does. A package is
// cooked already.
bool CookAndMount(const std::filesystem::path& root, RuntimeAssets& assets, LoggingProvider& logging, JobSystem* jobs)
{
    ContentImporterSet importers(jobs);
    const bool cooked =
        IsPackageFile(root) || ImportAssetsOnDemand(root.string(), importers.Registry(), logging);
    return MountContentRoot(root, assets).Error.empty() && cooked;
}

bool CookAndMountAll(std::span<const std::filesystem::path> roots, RuntimeAssets& assets, LoggingProvider& logging,
                     JobSystem* jobs)
{
    bool mounted = true;
    for (const std::filesystem::path& root : roots)
        mounted &= CookAndMount(root, assets, logging, jobs);
    return mounted;
}
} // namespace

bool MountProjectContent(const ProjectDescriptor& project,
                         RuntimeAssets& assets,
                         LoggingProvider& logging,
                         JobSystem* jobs)
{
    const std::vector<std::filesystem::path> roots(project.ContentRoots.begin(), project.ContentRoots.end());
    return CookAndMountAll(roots, assets, logging, jobs);
}

void MountEngineContent(RuntimeAssets& assets, LoggingProvider& logging, JobSystem* jobs)
{
    (void)CookAndMount(EngineContentRoot(), assets, logging, jobs);
}

bool MountEngineAndProjectContent(const ProjectDescriptor& project, RuntimeAssets& assets, LoggingProvider& logging)
{
    return CookAndMountAll(RootsAGameMounts(project.ContentRoots), assets, logging, nullptr);
}

void MountEditorContent(RuntimeAssets& assets, LoggingProvider& logging, JobSystem* jobs)
{
    (void)CookAndMount(EditorUiRoot(), assets, logging, jobs);
}

void MountProjectFileChange(const ProjectFileChange& change,
                            RuntimeAssets& assets,
                            const AssetImporterRegistry& importers,
                            LoggingProvider& logging)
{
    const std::string root = change.Root.string();
    if (change.What == ProjectFileChange::Kind::Gone)
    {
        (void)ForgetImportedSource(root, change.File.lexically_relative(change.Root).generic_string(),
                                   assets.Registry);
        (void)assets.Registry.Unregister(change.AssetPath, assets.Registry.MountHolding(change.File));
        return;
    }
    if (importers.FindByExtension(change.File.extension().generic_string()) == nullptr)
    {
        (void)RegisterAssetFile(change.AssetPath, change.File, assets.Registry, assets.Assets.Kinds());
        return;
    }
    (void)ImportAssetsOnDemand(root, importers, logging);
    (void)MountContentRoot(change.Root, assets);
}
