#pragma once

#include "problems/ProblemList.h"
#include "vocabulary/UndeclaredTagRows.h"
#include "workspace/SceneStamp.h"

#include <ecs/EntityId.h>

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

class ComponentPropertySource;
class EditorWorkspace;
class TagDeclarations;
class WorldDocument;

// The gameplay tags a scene's entities name that the project declares nowhere: a row each for the one selected entity,
// and every one in the scene as a problem.
class UndeclaredEntityTags
{
public:
    UndeclaredEntityTags(EditorWorkspace& workspace, const ComponentPropertySource& components,
                         TagDeclarations& declarations, std::function<void(std::string)> refused);

    // Offers in every open scene what was declared since.
    void Update();
    [[nodiscard]] std::vector<Problem> Problems(const DocumentRef& document);
    [[nodiscard]] UndeclaredTagRows& Rows() { return SelectedRows; }

private:
    using TagsByEntity = std::map<EntityId, std::vector<std::string>>;

    // Looked for again only when the scene or a declaration changed. Valid until the next call.
    [[nodiscard]] const TagsByEntity& InFocusScene();
    [[nodiscard]] TagsByEntity Find(const EditorDocument& scene) const;
    [[nodiscard]] std::vector<std::string> OnSelected();

    WorldDocument& Level;
    const ComponentPropertySource& Components;
    TagDeclarations& Declarations;
    UndeclaredTagRows SelectedRows;
    TagsByEntity Found;
    SceneStamp Scene;
    std::uint64_t DeclarationsRevision = 0;
    std::uint64_t OfferedRevision = 0;
};
