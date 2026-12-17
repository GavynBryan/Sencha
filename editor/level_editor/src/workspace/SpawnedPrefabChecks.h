#pragma once

#include "problems/ProblemList.h"

#include <map>
#include <string>
#include <vector>

class EditorDocument;

// Every scene, as last saved or cooked, that carries a component the game only
// spawns whole while it is not one entity and its children: the run could never
// spawn it (docs/editor/level-design.md, "Play").
class SpawnedPrefabChecks
{
public:
    void Check(const EditorDocument& document);
    // `focus` locates the problems of the document it has open.
    [[nodiscard]] std::vector<Problem> Problems(const EditorDocument& focus, const DocumentRef& focusRef) const;

private:
    std::map<std::string, std::vector<Problem>> ByScene; // by file
};

// What keeps `document` from spawning, one problem for each entity standing at
// its top beside the one that has to hold everything.
[[nodiscard]] std::vector<Problem> SpawnedPrefabProblems(const EditorDocument& document);
