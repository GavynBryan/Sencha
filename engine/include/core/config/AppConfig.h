#pragma once

#include <core/json/JsonValue.h>

#include <optional>
#include <string>
#include <string_view>

// What the application is, to a player and on disk.
struct EngineAppConfig
{
    // Names its folder (IsApplicationId). Empty takes one from Name.
    std::string Id{};
    std::string Name = "Sencha Application";
    std::string Version{};
    // Which build of that version this is.
    std::string Build{};
};

// The folder its settings, saves and logs go under, in each of their roots. Two applications
// that answer the same share them.
[[nodiscard]] std::string ApplicationFolderName(const EngineAppConfig& app);

// Whether `text` can be an application's Id.
[[nodiscard]] bool IsApplicationId(std::string_view text);

// Its name, and the version and build it states, for a log.
[[nodiscard]] std::string DescribeApplication(const EngineAppConfig& app);

struct AppConfigError
{
    std::string Message;
};

std::optional<EngineAppConfig> DeserializeAppConfig(
    const JsonValue& root,
    AppConfigError* error = nullptr);
