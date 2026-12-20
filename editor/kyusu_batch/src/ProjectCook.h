#pragma once

#include <iosfwd>
#include <span>
#include <string>

class LoggingProvider;
struct ProjectDescriptor;

enum class ProjectCookResult
{
    Cooked,
    SceneFailed,
    CouldNotStart,
};

// Cooks what is out of date, as Play does, with the components and data types of
// the project's game module: the scenes a running game can ask for, each after
// what it names, then `targets` (.sscene or .sworld, relative to the content
// root), or every other scene and world when there are none. `out` gets one line
// per scene and per failure.
[[nodiscard]] ProjectCookResult CookProject(ProjectDescriptor& project, std::span<const std::string> targets,
                                            LoggingProvider& logging, std::ostream& out);
