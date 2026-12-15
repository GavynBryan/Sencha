#include <platform/UserPaths.h>

#include <cstdlib>
#include <optional>

namespace
{
    std::optional<std::filesystem::path> DirectoryNamedBy(const char* variable)
    {
        const char* value = std::getenv(variable);
        if (value == nullptr || value[0] == '\0')
            return std::nullopt;
        return value;
    }

#if !defined(_WIN32)
    std::filesystem::path XdgDirectory(const char* variable, const std::filesystem::path& underHome)
    {
        if (const auto named = DirectoryNamedBy(variable))
            return *named;
        if (const auto home = DirectoryNamedBy("HOME"))
            return *home / underHome;
        return ".";
    }
#endif
}

#if defined(_WIN32)

std::filesystem::path UserConfigDirectory()
{
    return DirectoryNamedBy("APPDATA").value_or(".");
}

std::filesystem::path UserDataDirectory()
{
    return DirectoryNamedBy("LOCALAPPDATA").value_or(".");
}

#else

std::filesystem::path UserConfigDirectory()
{
    return XdgDirectory("XDG_CONFIG_HOME", ".config");
}

std::filesystem::path UserDataDirectory()
{
    return XdgDirectory("XDG_DATA_HOME", ".local/share");
}

#endif
