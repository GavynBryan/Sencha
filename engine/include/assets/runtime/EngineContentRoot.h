#pragma once

#include <filesystem>
#include <string_view>

// A directory Sencha ships: the one the environment variable `overrideName` names,
// else share/sencha/<name> of the install this executable is in, else `source` in
// the tree it was built from. Empty when none of them is there.
[[nodiscard]] std::filesystem::path ShippedDirectory(const char* overrideName, std::string_view name,
                                                     const std::filesystem::path& source);

[[nodiscard]] std::filesystem::path EngineContentRoot();
