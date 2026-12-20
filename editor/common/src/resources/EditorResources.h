#pragma once

#include <filesystem>

// What the editor ships beside its code, in an install or in the source tree.
[[nodiscard]] std::filesystem::path EditorUiDirectory();       // authored documents, styles and icons
[[nodiscard]] std::filesystem::path EditorThemeDirectory();
[[nodiscard]] std::filesystem::path EditorMeshDirectory();     // what component visuals draw
[[nodiscard]] std::filesystem::path EditorBrandingDirectory(); // the product's own icons
