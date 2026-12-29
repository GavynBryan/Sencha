#include "workspace/EntityProblems.h"

#include "document/EditorDocument.h"
#include "document/EntityLabel.h"
#include "workspace/LevelLocation.h"

#include <format>

void EntityProblems::Add(EntityId entity, const std::string& what)
{
    if (Scene.IsSceneInstanceMember(entity)
        && !SaidOfPrefab.emplace(Scene.SceneInstanceSourceOf(entity), what).second)
        return;
    Found.push_back({ .Severity = ProblemSeverity::Warning,
                      .Message = std::format("{} {}", EntityLabel(Scene, entity), what),
                      .Location = EntityLocationKey(Scene.GetScene(), entity),
                      .Document = Document });
}
