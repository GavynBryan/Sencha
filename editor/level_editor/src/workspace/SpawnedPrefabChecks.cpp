#include "SpawnedPrefabChecks.h"

#include "LevelLocation.h"
#include "document/BrushComponents.h"
#include "document/DocumentCook.h"
#include "document/EditorDocument.h"
#include "document/EntityLabel.h"
#include "document/WorldDocument.h"
#include "project/LoadableScenes.h"

#include <app/SpawnedPrefabComponents.h>
#include <world/registry/Registry.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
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

    struct Carrier
    {
        EntityId Entity;
        std::string_view Component;
    };

    // The first entity carrying a component the game spawns whole, and one such component.
    std::optional<Carrier> FindCarrier(const World& world)
    {
        for (const EntityId entity : world.GetAliveEntities())
            if (const std::vector<std::string_view> carried =
                    SpawnedWholeBy(world, entity, static_cast<SpawnedPrefabComponents*>(nullptr));
                !carried.empty())
                return Carrier{ entity, carried.front() };
        return std::nullopt;
    }

    // What takes a brush's cells out of the prefab's top.
    std::string CellFix(const World& world, EntityId brush, std::string_view label)
    {
        if (world.IsRegistered<VolumeSensor>() && world.HasComponent<VolumeSensor>(brush))
            return std::format("Turn off Visible in game and set Collision to None on '{}'.", label);
        return std::format("Turn '{}' into a mesh or move it out of the prefab.", label);
    }

    std::string FileKey(std::string_view displayName)
    {
        std::error_code ec;
        return std::filesystem::weakly_canonical(std::filesystem::path(std::string(displayName)), ec).generic_string();
    }
}

std::vector<Problem> SpawnedPrefabProblems(const EditorDocument& document)
{
    if (LiesAmongLevels(document.SourceAssetPath()))
        return {};
    const std::optional<Carrier> carrier = FindCarrier(document.GetRegistry().Components);
    if (!carrier)
        return {};
    const CookedTop top = CookedTopEntities(document);
    if (top.Count() == 1)
        return {};

    const EditorScene& scene = document.GetScene();
    EntityId root = carrier->Entity;
    while (std::ranges::find(top.Entities, root) == top.Entities.end() && scene.GetParent(root).IsValid())
        root = scene.GetParent(root);
    const std::string prefab = std::filesystem::path(std::string(document.GetDisplayName())).stem().string();
    const std::string rootLabel = EntityLabel(document, root);
    const auto problem = [&](EntityId entity, std::string_view what, std::string_view fix) {
        return Problem{
            .Severity = ProblemSeverity::Error,
            .Message = std::format("Prefab '{}' can never be spawned: {} beside '{}' at its top, and a prefab with {} "
                                   "spawns as one object with everything under it. {}",
                                   prefab, what, rootLabel, carrier->Component, fix),
            .Location = EntityLocationKey(scene, entity),
        };
    };
    std::vector<Problem> problems;
    for (const EntityId entity : top.Entities)
        if (entity != root)
        {
            const std::string label = EntityLabel(document, entity);
            problems.push_back(problem(entity, std::format("'{}' stands", label),
                                       std::format("Parent '{}' under '{}'.", label, rootLabel)));
        }
    for (const EntityId brush : top.Cells)
    {
        const std::string label = EntityLabel(document, brush);
        problems.push_back(problem(brush, std::format("the faces of '{}' cook into a cell that stands", label),
                                   CellFix(document.GetRegistry().Components, brush, label)));
    }
    return problems;
}

void SpawnedPrefabChecks::Check(const EditorDocument& document)
{
    if (document.HasFilePath())
    {
        std::vector<Problem> problems = SpawnedPrefabProblems(document);
        if (problems.empty())
            ByScene.erase(FileKey(document.GetDisplayName()));
        else
            ByScene[FileKey(document.GetDisplayName())] = std::move(problems);
        ++Revision;
    }
    Prune();
}

void SpawnedPrefabChecks::CheckSaved(WorldDocument& world, std::span<const std::string> saved)
{
    world.VisitOpenZones([&](ZoneId, const EditorDocument& document, const auto&) {
        if (std::ranges::find(saved, document.SourceAssetPath()) != saved.end())
            Check(document);
    });
    Prune();
}

void SpawnedPrefabChecks::Prune()
{
    std::error_code ec;
    if (std::erase_if(ByScene, [&](const auto& scene) { return !std::filesystem::exists(scene.first, ec); }) > 0)
        ++Revision;
}

const std::vector<Problem>& SpawnedPrefabChecks::Problems(const EditorDocument& focus, const DocumentRef& focusRef)
{
    const std::string_view focusName = focus.HasFilePath() ? focus.GetDisplayName() : std::string_view{};
    if (ListedRevision == Revision && ListedFocus == focusName && ListedFocusRef == focusRef)
        return Listed;
    if (ListedFocus != focusName)
        ListedFocusFile = focusName.empty() ? std::string{} : FileKey(focusName);
    ListedFocus = std::string(focusName);
    ListedFocusRef = focusRef;
    ListedRevision = Revision;

    Listed.clear();
    for (const auto& [file, problems] : ByScene)
        for (Problem problem : problems)
        {
            if (file == ListedFocusFile)
                problem.Document = focusRef;
            else
                problem.Location.clear();
            Listed.push_back(std::move(problem));
        }
    return Listed;
}
