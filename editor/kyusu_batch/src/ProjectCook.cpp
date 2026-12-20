#include "ProjectCook.h"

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
#include <core/console/ConsoleRegistry.h>
#include <jobs/AsyncTaskQueue.h>

#include <algorithm>
#include <filesystem>
#include <ostream>
#include <vector>

namespace
{
    constexpr std::string_view kProfile = "full";
    constexpr std::string_view kSceneExtension = ".sscene";
    constexpr std::string_view kWorldExtension = ".sworld";

    std::vector<std::string> ScenesAGameCanAskFor(const ProjectDescriptor& project)
    {
        LoadableScenes scenes;
        const std::vector<std::filesystem::path> roots(project.ContentRoots.begin(), project.ContentRoots.end());
        (void)scenes.Refresh(project.AssetsRoot(), roots);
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

    std::vector<CookList> ListsForEverything(const ProjectDescriptor& project)
    {
        std::vector<CookList> lists{ { .Scenes = ScenesAGameCanAskFor(project) } };
        const std::vector<std::filesystem::path> root{ project.AssetsRoot() };
        for (const ProjectFile& file : ScanProjectFiles(root))
        {
            std::vector<std::string>& scenes = lists.front().Scenes;
            if (file.Extension == kWorldExtension)
                lists.push_back({ .World = file.FilePath });
            else if (file.Extension == kSceneExtension && std::ranges::find(scenes, file.AssetPath) == scenes.end())
                scenes.push_back(file.AssetPath);
        }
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

    bool CookInTurn(CookSession& cook, AsyncTaskQueue& tasks, std::span<const CookList> lists, std::ostream& out)
    {
        bool allCooked = true;
        for (const CookList& list : lists)
        {
            if (!cook.StartList(list, kProfile, {}))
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
                              LoggingProvider& logging, std::ostream& out)
{
    if (const std::string* missing = FirstMissing(project, targets))
    {
        out << "no scene or world '" << *missing << "' in " << project.AssetsRoot().generic_string() << '\n';
        return ProjectCookResult::CouldNotStart;
    }

    // Stays loaded until the process ends: everything below holds its types.
    LoadedModule module;
    if (!project.GameModulePath.empty())
    {
        std::string error;
        module = GameModuleLoader{}.Load(project.GameModulePath, &error);
        if (!module.IsValid())
        {
            out << "could not load the game module '" << project.GameModulePath << "': " << error << '\n';
            return ProjectCookResult::CouldNotStart;
        }
    }

    const ModuleComponents components(module.Instance);
    RuntimeAssets assets(logging, EditorSceneSerializers(), RuntimeAssets::ReferenceOnly{});
    RegisterLevelConventionsData(assets.DataTypes, assets.DataSchemas);
    if (module.IsValid())
        RegisterGameDataAssets(*module.Instance, assets);
    MountProjectContent(project, assets, logging);
    MountEngineContent(assets, logging);

    ConsoleRegistry console;
    AsyncTaskQueue tasks(0);
    WorldDocument nothingOpen(logging, WorldDocument::UserState::Ignored);
    CookSession cook(logging, console, tasks, nothingOpen, &project, &assets);

    cook.SetSceneObserver([&out, root = project.AssetsRoot()](const EditorDocument& scene) {
        const std::filesystem::path file(std::string(scene.GetDisplayName()));
        out << "cook " << file.lexically_proximate(root).generic_string() << std::endl;
    });
    const std::vector<CookList> lists = targets.empty() ? ListsForEverything(project) : ListsForTargets(project, targets);
    return CookInTurn(cook, tasks, lists, out) ? ProjectCookResult::Cooked : ProjectCookResult::SceneFailed;
}
