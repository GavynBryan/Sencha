#pragma once

#include <ecs/EntityId.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class EditorDocument;
class LoggingProvider;
struct RuntimeAssets;

// A scene source placed on its own, at the identity, in a document nothing else is in.
struct SceneAlone
{
    std::unique_ptr<EditorDocument> Document;
    EntityId Root{}; // the placement's
};

// No document when the source cannot be placed; `error` says why. Without assets, asset fields stay unresolved.
[[nodiscard]] SceneAlone PlaceSceneAlone(const std::string& source, std::vector<std::filesystem::path> roots,
                                         RuntimeAssets* assets, LoggingProvider& logging, std::string* error);
