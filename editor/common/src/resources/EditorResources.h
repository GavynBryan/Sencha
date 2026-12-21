#pragma once

#include <filesystem>

// What the editor ships beside its code: in an install, in the source tree it was
// built from, or under SENCHA_EDITOR_RESOURCES. Empty when none of those is there.
[[nodiscard]] std::filesystem::path EditorUiDirectory();       // authored documents, styles and icons
[[nodiscard]] std::filesystem::path EditorThemeDirectory();
[[nodiscard]] std::filesystem::path EditorMeshDirectory();     // what component visuals draw
[[nodiscard]] std::filesystem::path EditorBrandingDirectory(); // the product's own icons
