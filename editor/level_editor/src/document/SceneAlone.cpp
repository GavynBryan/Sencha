#include "SceneAlone.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"

#include <assets/runtime/RuntimeAssets.h>

SceneAlone PlaceSceneAlone(const std::string& source, std::vector<std::filesystem::path> roots,
                           RuntimeAssets* assets, LoggingProvider& logging, std::string* error)
{
    auto document = std::make_unique<EditorDocument>(logging);
    document->SetContentRoots(std::move(roots));
    if (assets != nullptr)
        document->SetAssetEnvironment(*assets);

    const SceneInstanceId placed = document->PlaceSceneInstance(source, Transform3f::Identity(), {}, error);
    if (!placed.IsValid())
        return {};
    const EntityId root = document->GetScene().EntityWithPersistentId(PersistentEntityId{ placed.Value });
    if (!root.IsValid())
    {
        if (error != nullptr)
            *error = "the placement of '" + source + "' has no root";
        return {};
    }
    return { .Document = std::move(document), .Root = root };
}
