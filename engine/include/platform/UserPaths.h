#pragma once

#include <filesystem>

// Where a user's settings live: %APPDATA% on Windows, elsewhere
// $XDG_CONFIG_HOME, else $HOME/.config. The working directory if none is set.
[[nodiscard]] std::filesystem::path UserConfigDirectory();

// Where a user's saves live: %LOCALAPPDATA% on Windows, elsewhere
// $XDG_DATA_HOME, else $HOME/.local/share. The working directory if none is set.
[[nodiscard]] std::filesystem::path UserDataDirectory();
