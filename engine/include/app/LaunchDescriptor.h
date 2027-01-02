#pragma once

#include <core/config/AppConfig.h>
#include <core/json/JsonValue.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// What a game process runs: docs/gameplay/launch.md.
struct LaunchDescriptor
{
    // None leaves the game to name itself.
    std::optional<EngineAppConfig> App{};
    std::filesystem::path Module{};
    // Folders or packages, in mount order.
    std::vector<std::string> ContentRoots{};
    bool Mods = false;
};

// Its relative paths are from `folder`. When `json` is not a launch descriptor, returns none and
// names the field that is wrong in `error`.
[[nodiscard]] std::optional<LaunchDescriptor> ParseLaunchDescriptor(const JsonValue& json,
                                                                    const std::filesystem::path& folder,
                                                                    std::string& error);

// The same, of a file, whose paths are from the folder it is in. `error` names the file.
[[nodiscard]] std::optional<LaunchDescriptor> ReadLaunchDescriptor(const std::filesystem::path& file,
                                                                   std::string& error);

// Where a game's own is: launch.json beside the executable, wherever it was started from.
// Empty when the platform cannot say where that is.
[[nodiscard]] std::filesystem::path LaunchDescriptorFile();
