#include "recording/PlayRecordingFolder.h"

#include <core/config/EngineConfig.h>
#include <core/text/Slug.h>

std::filesystem::path PlayRecordingFolder(const EngineConfig& config, std::string_view project)
{
    if (config.Debug.LogRoot.empty())
        return {};
    const std::string slug = SlugOf(project);
    return std::filesystem::path(config.Debug.LogRoot) / "kyusu" / "recordings" / (slug.empty() ? "project" : slug);
}
