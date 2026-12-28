#include "resources/EditorResources.h"

#include <assets/runtime/EngineContentRoot.h>

#include <SDL3/SDL.h>

namespace
{
const char* GivenFolder()
{
    return SDL_getenv_unsafe("SENCHA_EDITOR_RESOURCES");
}

std::filesystem::path EditorFolder()
{
    const char* given = GivenFolder();
    return given != nullptr ? std::filesystem::path(given) : ShippedFolder() / "editor";
}
}

std::filesystem::path EditorUiRoot()
{
    return GivenFolder() != nullptr ? EditorUiSources() : EditorFolder() / "ui.spak";
}

std::filesystem::path EditorUiSources() { return EditorFolder() / "ui"; }
std::filesystem::path EditorThemeDirectory() { return EditorFolder() / "themes"; }
std::filesystem::path EditorMeshDirectory() { return EditorFolder() / "meshes"; }
std::filesystem::path EditorBrandingDirectory() { return EditorFolder() / "branding"; }
