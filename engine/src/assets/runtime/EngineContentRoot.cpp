#include <assets/runtime/EngineContentRoot.h>

#include <SDL3/SDL.h>

#include <system_error>

namespace
{
    bool IsDirectory(const std::filesystem::path& candidate)
    {
        std::error_code ec;
        return !candidate.empty() && std::filesystem::is_directory(candidate, ec);
    }
}

std::filesystem::path ShippedDirectory(const char* overrideName, std::string_view name,
                                       const std::filesystem::path& source)
{
    if (const char* given = SDL_getenv_unsafe(overrideName); given != nullptr && IsDirectory(given))
        return given;

    if (const char* base = SDL_GetBasePath(); base != nullptr)
    {
        const std::filesystem::path installed = std::filesystem::path(base) / ".." / "share" / "sencha" / name;
        if (IsDirectory(installed))
            return installed.lexically_normal();
    }

    return IsDirectory(source) ? source : std::filesystem::path{};
}

std::filesystem::path EngineContentRoot()
{
#ifdef SENCHA_ENGINE_CONTENT_DIR
    return ShippedDirectory("SENCHA_ENGINE_CONTENT", "content", SENCHA_ENGINE_CONTENT_DIR);
#else
    return ShippedDirectory("SENCHA_ENGINE_CONTENT", "content", {});
#endif
}
