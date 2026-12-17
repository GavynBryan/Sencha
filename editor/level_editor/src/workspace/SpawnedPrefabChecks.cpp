#include "SpawnedPrefabChecks.h"

#include "LevelLocation.h"
#include "document/DocumentCook.h"
#include "document/EditorDocument.h"
#include "document/EntityLabel.h"
#include "project/LoadableScenes.h"

#include <app/SpawnedPrefabComponents.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <string_view>

namespace
{
    template <typename... Components>
    std::vector<std::string_view> SpawnedWholeBy(const World& world, EntityId entity, ComponentSet<Components...>*)
    {
        std::vector<std::string_view> names;
        ((world.HasComponent<Components>(entity) ? names.push_back(TypeSchema<Components>::Name) : void()), ...);
        return names;
    }

    std::string FileKey(const EditorDocument& document)
    {
        std::error_code ec;
        return std::filesystem::weakly_canonical(std::filesystem::path(document.GetDisplayName()), ec).generic_string();
    }
}

std::vector<Problem> SpawnedPrefabProblems(const EditorDocument& document)
{
    if (LiesAmongLevels(document.SourceAssetPath()))
        return {};
    const EditorScene& scene = document.GetScene();
    const World& world = document.GetRegistry().Components;
    EntityId carrier;
    std::vector<std::string_view> carried;
    for (const EntityId entity : world.GetAliveEntities())
    {
        carried = SpawnedWholeBy(world, entity, static_cast<SpawnedPrefabComponents*>(nullptr));
        if (!carried.empty())
        {
            carrier = entity;
            break;
        }
    }
    if (!carrier.IsValid())
        return {};
    const std::vector<EntityId> top = CookedTopEntities(document);
    if (top.size() == 1)
        return {};

    EntityId root = carrier;
    while (std::ranges::find(top, root) == top.end() && scene.GetParent(root).IsValid())
        root = scene.GetParent(root);
    const std::string prefab = std::filesystem::path(std::string(document.GetDisplayName())).stem().string();
    const std::string rootLabel = EntityLabel(document, root);
    std::vector<Problem> problems;
    for (const EntityId entity : top)
    {
        if (entity == root)
            continue;
        const std::string label = EntityLabel(document, entity);
        problems.push_back({
            .Severity = ProblemSeverity::Error,
            .Message = std::format("Prefab '{}' can never be spawned: '{}' stands beside '{}' at its top, and a "
                                   "prefab with {} spawns as one object with everything under it. Parent '{}' "
                                   "under '{}'.",
                                   prefab, label, rootLabel, carried.front(), label, rootLabel),
            .Location = EntityLocationKey(scene, entity),
        });
    }
    return problems;
}

void SpawnedPrefabChecks::Check(const EditorDocument& document)
{
    if (!document.HasFilePath())
        return;
    std::vector<Problem> problems = SpawnedPrefabProblems(document);
    if (problems.empty())
        ByScene.erase(FileKey(document));
    else
        ByScene[FileKey(document)] = std::move(problems);
}

std::vector<Problem> SpawnedPrefabChecks::Problems(const EditorDocument& focus, const DocumentRef& focusRef) const
{
    const std::string focusKey = focus.HasFilePath() ? FileKey(focus) : std::string{};
    std::vector<Problem> all;
    for (const auto& [file, problems] : ByScene)
        for (Problem problem : problems)
        {
            if (file == focusKey)
                problem.Document = focusRef;
            else
                problem.Location.clear();
            all.push_back(std::move(problem));
        }
    return all;
}
