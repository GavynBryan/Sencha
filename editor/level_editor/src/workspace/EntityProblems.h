#pragma once

#include "problems/ProblemList.h"

#include <ecs/EntityId.h>

#include <set>
#include <string>
#include <utility>
#include <vector>

class EditorDocument;

// Warnings about a scene's entities, each located by the entity's persistent id. What is wrong with a prefab is said
// once however often the scene places it.
class EntityProblems
{
public:
    EntityProblems(const EditorDocument& scene, DocumentRef document) : Scene(scene), Document(std::move(document)) {}

    // `what` follows the entity's name.
    void Add(EntityId entity, const std::string& what);
    [[nodiscard]] std::vector<Problem> Take() { return std::move(Found); }

private:
    const EditorDocument& Scene;
    DocumentRef Document;
    std::vector<Problem> Found;
    std::set<std::pair<std::string, std::string>> SaidOfPrefab;
};
