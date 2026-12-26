#include <assets/runtime/EngineContentRoot.h>

#include <SDL3/SDL.h>

#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace
{
const int kInThisLibrary = 0;

#ifdef _WIN32
std::filesystem::path EngineLibraryFile()
{
    HMODULE library = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&kInThisLibrary), &library))
        return {};
    std::wstring name(32768, L'\0'); // the longest path Windows has
    name.resize(GetModuleFileNameW(library, name.data(), static_cast<DWORD>(name.size())));
    return name;
}
#else
std::filesystem::path EngineLibraryFile()
{
    Dl_info library{};
    return dladdr(&kInThisLibrary, &library) != 0 ? std::filesystem::path(library.dli_fname) : std::filesystem::path{};
}
#endif

std::filesystem::path FindShippedFolder()
{
    std::error_code ec;
    const std::filesystem::path library = std::filesystem::weakly_canonical(EngineLibraryFile(), ec);
    return library.parent_path().parent_path() / "share" / "sencha";
}
}

std::filesystem::path ShippedFolder()
{
    static const std::filesystem::path folder = FindShippedFolder();
    return folder;
}

std::filesystem::path EngineContentRoot()
{
    if (const char* given = SDL_getenv_unsafe("SENCHA_ENGINE_CONTENT"); given != nullptr)
        return given;
    return ShippedFolder() / "engine.spak";
}

std::vector<std::filesystem::path> RootsAGameMounts(std::span<const std::string> own)
{
    std::vector<std::filesystem::path> roots{ EngineContentRoot() };
    roots.insert(roots.end(), own.begin(), own.end());
    return roots;
}
