#pragma once

#include <filesystem>

// What the editor ships beside its code, in the folder SENCHA_EDITOR_RESOURCES names, else
// in the engine's ShippedFolder().

// The content root its own UI is mounted from: a package, or with SENCHA_EDITOR_RESOURCES
// the sources, which are then cooked and watched like a project's.
[[nodiscard]] std::filesystem::path EditorUiRoot();
[[nodiscard]] std::filesystem::path EditorUiSources();         // authored documents, styles and icons
[[nodiscard]] std::filesystem::path EditorThemeDirectory();
[[nodiscard]] std::filesystem::path EditorMeshDirectory();     // what component visuals draw
[[nodiscard]] std::filesystem::path EditorBrandingDirectory(); // the product's own icons
