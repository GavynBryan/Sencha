#include "project/ProjectContentMount.h"

#include "project/Project.h"
#include "project/ProjectFileSteps.h"
#include "resources/EditorResources.h"

#include <assets/runtime/EngineContentRoot.h>
#include <assets/cook/ContentImporters.h>
#include <assets/cook/ImportOnDemand.h>
#include <assets/runtime/ContentMount.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>

#include <string>

namespace
{
// The runtime's resolution of one root: authored scan, sources cooked on demand
// (hash-gated, so an unchanged source costs a lookup), then what the cook left.
// The cook is what makes the Solid viewport WYSIWYG.
bool MountSourceRoot(const std::string& root, RuntimeAssets& assets, LoggingProvider& logging, JobSystem* jobs)
{
    const ContentRootPaths paths = ResolveContentRoot(root);
    ScanContentRoot(paths, assets);
    bool imported = false;
    {
        ContentImporterSet importers(jobs);
        imported = ImportAssetsOnDemand(root, importers.Registry(), assets.Registry, logging);
    }
    RegisterCookedContent(paths, assets);
    return imported;
}
} // namespace

bool MountProjectContent(const ProjectDescriptor& project,
                         RuntimeAssets& assets,
                         LoggingProvider& logging,
                         JobSystem* jobs)
{
    Logger& log = logging.GetLogger<ProjectDescriptor>();
    bool imported = true;
    for (const std::string& root : project.ContentRoots)
        imported &= MountSourceRoot(root, assets, logging, jobs);
    log.Info("assets: mounted {} content root(s)", project.ContentRoots.size());
    return imported;
}

bool MountEngineAndProjectContent(const ProjectDescriptor& project, RuntimeAssets& assets, LoggingProvider& logging)
{
    if (const std::filesystem::path root = EngineContentRoot(); !root.empty())
    {
        (void)MountSourceRoot(root.string(), assets, logging, nullptr);
        logging.GetLogger<ProjectDescriptor>().Info("assets: mounted engine content at '{}'", root.string());
    }
    return MountProjectContent(project, assets, logging);
}

void MountEditorContent(RuntimeAssets& assets, LoggingProvider& logging, JobSystem* jobs)
{
    Logger& log = logging.GetLogger<ProjectDescriptor>();
    const std::string root = EditorUiDirectory().string();
    if (root.empty())
    {
        log.Error("assets: the editor's UI is not installed, and SENCHA_EDITOR_RESOURCES names none");
        return;
    }
    (void)MountSourceRoot(root, assets, logging, jobs);
    log.Info("assets: mounted editor UI content at '{}'", root);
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
    (void)RegisterAssetFile(change.AssetPath, change.File, assets.Registry, assets.Assets.Kinds());
    if (importers.FindByExtension(change.File.extension().generic_string()) != nullptr)
        (void)ImportAssetsOnDemand(root, importers, assets.Registry, logging);
}
