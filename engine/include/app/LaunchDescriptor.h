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
    // Empty leaves the game to name itself.
    std::optional<EngineAppConfig> App{};
    std::filesystem::path Module{};
    // Folders or packages, in mount order.
    std::vector<std::string> ContentRoots{};
    bool Mods = false;
};

// Its relative paths are from `folder`. Nothing and an error that names the field when `json` is not one.
[[nodiscard]] std::optional<LaunchDescriptor> ParseLaunchDescriptor(const JsonValue& json,
                                                                    const std::filesystem::path& folder,
                                                                    std::string& error);

// The same, of a file, whose paths are from the folder it is in.
[[nodiscard]] std::optional<LaunchDescriptor> ReadLaunchDescriptor(const std::filesystem::path& file,
                                                                   std::string& error);

// Where a game's own is: launch.json beside the executable, wherever it was started from.
[[nodiscard]] std::filesystem::path LaunchDescriptorFile();
