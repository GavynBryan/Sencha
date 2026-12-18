#include <core/config/DebugConfig.h>

namespace
{
    const JsonValue* FindEither(const JsonValue& root, const char* a, const char* b)
    {
        if (const JsonValue* value = root.Find(a))
            return value;
        return root.Find(b);
    }

    bool ReadBoolEither(const JsonValue& root,
                        const char* a,
                        const char* b,
                        bool& out,
                        std::string& error)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (!value)
            return true;
        if (!value->IsBool())
        {
            error = std::string("debug config: '") + a + "' must be a boolean";
            return false;
        }
        out = value->AsBool();
        return true;
    }

    const std::string* FindString(const JsonValue& root, const char* a, const char* b, std::string& error)
    {
        const JsonValue* value = FindEither(root, a, b);
        if (value == nullptr || value->IsString())
            return value != nullptr ? &value->AsString() : nullptr;
        error = std::string("debug config: '") + a + "' must be a string";
        return nullptr;
    }

    void ReadLogLevel(const JsonValue& root, LogLevel& out, std::string& error)
    {
        const std::string* name = FindString(root, "logLevel", "log_level", error);
        if (name == nullptr)
            return;
        if (const std::optional<LogLevel> level = ParseLogLevel(*name))
            out = *level;
        else
            error = "debug config: 'logLevel' names no level: '" + *name + "'";
    }
}

std::optional<EngineDebugConfig> DeserializeDebugConfig(
    const JsonValue& root,
    DebugConfigError* error)
{
    if (!root.IsObject())
    {
        if (error) error->Message = "debug config: root must be a JSON object";
        return std::nullopt;
    }

    EngineDebugConfig config;
    std::string sectionError;

    if (!ReadBoolEither(root, "consoleLogging", "console_logging",
            config.ConsoleLogging, sectionError))
    {
        if (error) error->Message = sectionError;
        return std::nullopt;
    }

    ReadLogLevel(root, config.MinLogLevel, sectionError);
    if (const std::string* directory = FindString(root, "logRoot", "log_root", sectionError))
        config.LogRoot = *directory;
    if (!sectionError.empty())
    {
        if (error) error->Message = sectionError;
        return std::nullopt;
    }

    return config;
}
