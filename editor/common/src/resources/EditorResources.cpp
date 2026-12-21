#include "resources/EditorResources.h"

#include <assets/runtime/EngineContentRoot.h>

namespace
{
    std::filesystem::path EditorResource(const char* name)
    {
        const std::filesystem::path shipped =
            ShippedDirectory("SENCHA_EDITOR_RESOURCES", "editor", SENCHA_EDITOR_SOURCE_DIR);
        return shipped.empty() ? shipped : shipped / name;
    }
}

std::filesystem::path EditorUiDirectory() { return EditorResource("ui"); }
std::filesystem::path EditorThemeDirectory() { return EditorResource("themes"); }
std::filesystem::path EditorMeshDirectory() { return EditorResource("meshes"); }
std::filesystem::path EditorBrandingDirectory() { return EditorResource("branding"); }
