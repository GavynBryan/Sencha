#include "SceneSourceStage.h"

#include "document/EditorDocument.h"
#include "document/EditorScene.h"
#include "document/SceneAlone.h"

#include <algorithm>

std::unique_ptr<SceneSourceStage> SceneSourceStage::Prepare(const std::string& assetPath,
                                                            std::vector<std::filesystem::path> roots,
                                                            RuntimeAssets* assets, LoggingProvider& logging,
                                                            std::string* error)
{
    SceneAlone alone = PlaceSceneAlone(assetPath, std::move(roots), assets, logging, error);
    if (alone.Document == nullptr)
        return nullptr;
    std::unique_ptr<SceneSourceStage> stage(new SceneSourceStage());
    stage->RootEntity = alone.Root;
    stage->Stage = std::make_unique<DocumentStage>(std::move(alone.Document), assets, logging);
    return stage;
}

SceneSourceStage::~SceneSourceStage() = default;

void SceneSourceStage::Pose(const Transform3f& placement)
{
    Stage->Document().GetScene().SetTransform(RootEntity, placement);
}

bool SceneSourceStage::ChangedOnDisk()
{
    return Stage->Document().SourcesChangedOnDisk();
}

bool SceneSourceStage::DependsOnAny(std::span<const std::string> assetPaths) const
{
    return std::ranges::any_of(assetPaths, [this](const std::string& path) { return Stage->Document().DependsOnSource(path); });
}
