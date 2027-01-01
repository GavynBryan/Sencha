#pragma once

#include <optional>
#include <string>

// The project file an editor opens: what `--project` names, which it takes out of argv, and
// otherwise what SENCHA_PROJECT does.
std::optional<std::string> TakeProjectPath(int& argc, char** argv);
