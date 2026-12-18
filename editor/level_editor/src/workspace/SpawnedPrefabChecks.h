#pragma once

#include "problems/ProblemList.h"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

class EditorDocument;
class WorldDocument;

// Every scene, as last saved or cooked, that carries a component the game only
// spawns whole while it is not one entity and its children: the run could never
// spawn it (docs/editor/level-design.md, "Play").
class SpawnedPrefabChecks
{
public:
    // Checks `document`, and lets go of scenes whose file is gone.
    void Check(const EditorDocument& document);
    // Checks each document `world` has open among `saved`, the sources a save
    // wrote.
    void CheckSaved(WorldDocument& world, std::span<const std::string> saved);
    // `focus` locates the problems of the document it has open. Worked out
    // again only after a check, or for another focus.
    [[nodiscard]] const std::vector<Problem>& Problems(const EditorDocument& focus, const DocumentRef& focusRef);

private:
    void Prune();

    std::map<std::string, std::vector<Problem>> ByScene; // by file
    std::uint64_t Revision = 0;

    std::vector<Problem> Listed; // what Problems last returned
    std::uint64_t ListedRevision = 0;
    std::string ListedFocus; // the focus's name as the document gives it
    std::string ListedFocusFile;
    std::optional<DocumentRef> ListedFocusRef;
};

// What keeps `document` from spawning, one problem for each entity or brush
// cell standing at its top beside the one that has to hold everything.
[[nodiscard]] std::vector<Problem> SpawnedPrefabProblems(const EditorDocument& document);
