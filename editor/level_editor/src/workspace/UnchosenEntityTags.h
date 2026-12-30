#pragma once

#include "problems/ProblemList.h"
#include "workspace/SceneStamp.h"

#include <ecs/EntityId.h>

#include <string>
#include <utility>
#include <vector>

// A component's tag that has to be chosen and was not, as a problem at its entity.
class UnchosenEntityTags
{
public:
    // Looked for again only when the scene changed.
    [[nodiscard]] std::vector<Problem> Problems(const EditorDocument& scene, const DocumentRef& document);

private:
    // An entity, and the component and field it lacks, as the inspector names them.
    std::vector<std::pair<EntityId, std::string>> Found;
    SceneStamp Scene;
};
