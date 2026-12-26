#pragma once

#include <filesystem>
#include <string_view>

struct EngineConfig;

// Where the editor keeps the recordings of its play sessions of the project called `project`. Empty for an editor
// that was given nowhere to write logs.
[[nodiscard]] std::filesystem::path PlayRecordingFolder(const EngineConfig& config, std::string_view project);
