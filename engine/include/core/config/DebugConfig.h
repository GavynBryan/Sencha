#pragma once

#include <core/json/JsonValue.h>
#include <core/logging/LogLevel.h>

#include <optional>
#include <string>

struct EngineDebugConfig
{
    bool ConsoleLogging = true;

    // Messages below it are dropped; the log.level cvar changes it in a running engine.
    LogLevel MinLogLevel = LogLevel::Debug;

    // The directory log files live under, or empty to write none. The process
    // host chooses it, so a tool or a test never writes to a user's disk.
    std::string LogRoot;
};

struct DebugConfigError
{
    std::string Message;
};

std::optional<EngineDebugConfig> DeserializeDebugConfig(
    const JsonValue& root,
    DebugConfigError* error = nullptr);
