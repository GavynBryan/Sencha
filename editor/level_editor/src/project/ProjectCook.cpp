#include "ProjectCook.h"

#include "cook/CookedLeftovers.h"
#include "document/DocumentSerialization.h"
#include "document/EditorDocument.h"
#include "document/LevelConventions.h"
#include "document/WorldDocument.h"
#include "project/CookSession.h"
#include "project/LoadableScenes.h"
#include "project/ModuleComponents.h"
#include "project/Project.h"
#include "project/ProjectContentMount.h"
#include "project/ProjectFiles.h"

#include <app/Game.h>
#include <app/GameDataAssets.h>
#include <app/GameModuleLoader.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetPath.h>
#include <core/json/JsonParser.h>
#include <jobs/AsyncTaskQueue.h>
#include <render/EngineMaterialShaders.h>
#include <render/MaterialShaderCatalog.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <optional>
#include <ostream>
#include <vector>

namespace
{
    constexpr std::string_view kSceneExtension = ".sscene";
    constexpr std::string_view kWorldExtension = ".sworld";

    std::vector<std::string> ScenesAGameCanAskFor(const ProjectDescriptor& project)
    {
        LoadableScenes scenes;
        (void)scenes.Refresh(project.AssetsRoot(), project.ContentRootPaths());
        return { scenes.Paths().begin(), scenes.Paths().end() };
    }

    CookList ListOfOne(const ProjectDescriptor& project, const std::string& target)
    {
        if (target.ends_with(kWorldExtension))
            return { .World = project.AssetsRoot() / target };
        return { .Level = AssetPathOf(target) };
    }

    std::vector<CookList> ListsForTargets(const ProjectDescriptor& project, std::span<const std::string> targets)
    {
        std::vector<CookList> lists{ { .Scenes = ScenesAGameCanAskFor(project) } };
        for (const std::string& target : targets)
        {
            std::erase(lists.front().Scenes, AssetPathOf(target));
            lists.push_back(ListOfOne(project, target));
        }
        return lists;
    }

    // As asset paths: a world's cook covers them, and one that links zones cooks no other way.
    std::vector<std::string> ScenesHeldBy(const std::filesystem::path& world)
    {
        const std::optional<JsonValue> json = JsonParseFile(world);
        const std::optional<WorldPartitionManifest> manifest =
            json ? ReadWorldPartitionManifest(*json, nullptr) : std::nullopt;
        if (!manifest)
            return {}; // the world's own cook says what is wrong with it
        std::vector<std::string> held{ AssetPathOf(manifest->WorldSceneRef) };
        for (const ZoneHeader& zone : manifest->Zones)
            held.push_back(AssetPathOf(zone.SceneRef));
        return held;
    }

    std::vector<CookList> ListsForEverything(const ProjectDescriptor& project)
    {
        std::vector<CookList> worlds;
        std::vector<std::string> others;
        std::vector<std::string> cookedElsewhere = ScenesAGameCanAskFor(project);
        std::vector<CookList> lists{ { .Scenes = cookedElsewhere } };
        const std::vector<std::filesystem::path> root{ project.AssetsRoot() };
        for (const ProjectFile& file : ScanProjectFiles(root))
        {
            if (file.Extension == kSceneExtension)
                others.push_back(file.AssetPath);
            if (file.Extension != kWorldExtension)
                continue;
            worlds.push_back({ .World = file.FilePath });
            std::ranges::move(ScenesHeldBy(file.FilePath), std::back_inserter(cookedElsewhere));
        }
        std::ranges::copy_if(others, std::back_inserter(lists.front().Scenes), [&cookedElsewhere](const std::string& scene) {
            return std::ranges::find(cookedElsewhere, scene) == cookedElsewhere.end();
        });
        std::ranges::move(worlds, std::back_inserter(lists));
        return lists;
    }

    const std::string* FirstMissing(const ProjectDescriptor& project, std::span<const std::string> targets)
    {
        const auto missing = std::ranges::find_if(targets, [&project](const std::string& target) {
            std::error_code ec;
            return !(target.ends_with(kSceneExtension) || target.ends_with(kWorldExtension))
                || !std::filesystem::is_regular_file(project.AssetsRoot() / target, ec);
        });
        return missing != targets.end() ? &*missing : nullptr;
    }

    // With no worker threads, a task runs where it is pumped.
    void RunToTheEnd(const CookSession& cook, AsyncTaskQueue& tasks)
    {
        while (cook.IsActive())
        {
            (void)tasks.PumpWork();
            (void)tasks.DrainCompletions();
        }
    }

    bool CookInTurn(CookSession& cook, AsyncTaskQueue& tasks, std::span<const CookList> lists, std::string_view profile,
                    std::ostream& out)
    {
        bool allCooked = true;
        for (const CookList& list : lists)
        {
            if (!cook.StartList(list, profile, /*finished*/ {}))
            {
                out << "failed: " << cook.GetStatus().LastError << '\n';
                allCooked = false;
                continue;
            }
            RunToTheEnd(cook, tasks);
            for (const CookSession::Failure& failure : cook.Failures())
                out << "failed " << failure.Unit << ": " << failure.Reason << '\n';
            allCooked &= cook.Failures().empty();
        }
        return allCooked;
    }
}

ProjectCookResult CookProject(ProjectDescriptor& project, std::span<const std::string> targets,
                              std::string_view profile, LoggingProvider& logging, std::ostream& out)
{
    if (!HasCookProfile(project.CookProfiles, profile))
    {
        out << "the project has no cook profile '" << profile << "'\n";
        return ProjectCookResult::CouldNotStart;
    }
    if (const std::string* missing = FirstMissing(project, targets))
    {
        out << "no scene or world '" << *missing << "' in " << project.AssetsRoot().generic_string() << '\n';
        return ProjectCookResult::CouldNotStart;
    }

    // Stays loaded until the process ends: everything below holds its types.
    LoadedModule game;
    if (!project.GameModulePath.empty())
    {
        std::string error;
        game = GameModuleLoader{}.Load(project.GameModulePath, &error);
        if (!game.IsValid())
        {
            out << "could not load the game module '" << project.GameModulePath << "': " << error << '\n';
            return ProjectCookResult::CouldNotStart;
        }
    }

    // Lends the module's components to every scene loaded below, while held.
    const ModuleComponents components(game.Instance);
    MaterialShaderCatalog materialShaders;
    RegisterEngineMaterialShaders(materialShaders);
    RuntimeAssets assets(logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    assets.Materials.UseShaders(materialShaders);
    RegisterLevelConventionsData(assets.DataTypes, assets.DataSchemas);
    if (game.IsValid())
    {
        RegisterGameDataAssets(*game.Instance, assets);
        game.Instance->OnRegisterMaterialShaders(materialShaders);
    }
    std::vector<FileLock> cookedFoldersInUse =
        ClearAndHoldCookedFolders(project.ContentRootPaths(), logging.GetLogger<CookSession>());
    const bool imported = MountEngineAndProjectContent(project, assets, logging);
    if (!imported)
        out << "failed: the project's content did not all import and mount; the log says what\n";

    AsyncTaskQueue tasks(0);
    WorldDocument nothingOpen(logging, WorldDocument::UserState::Ignored);
    CookSession cook(logging, tasks, nothingOpen, &project, &assets);

    cook.SetSceneObserver([&out, root = project.AssetsRoot()](const EditorDocument& scene) {
        const std::filesystem::path file(std::string(scene.GetDisplayName()));
        out << "cook " << file.lexically_proximate(root).generic_string() << std::endl;
    });
    const std::vector<CookList> lists = targets.empty() ? ListsForEverything(project) : ListsForTargets(project, targets);
    const bool cooked = CookInTurn(cook, tasks, lists, profile, out);
    if (cooked) // so that what is packaged next holds nothing this cook replaced
    {
        cookedFoldersInUse.clear();
        cookedFoldersInUse = ClearAndHoldCookedFolders(project.ContentRootPaths(), logging.GetLogger<CookSession>());
    }
    return cooked && imported ? ProjectCookResult::Cooked : ProjectCookResult::SceneFailed;
}
