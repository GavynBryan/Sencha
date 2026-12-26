#pragma once

#include <iosfwd>
#include <span>
#include <string>
#include <string_view>

class LoggingProvider;
struct ProjectDescriptor;

enum class ProjectCookResult
{
    Cooked,
    SceneFailed,
    CouldNotStart,
};

// Cooks what is out of date, as Kyusu's Play does, with the components and data
// types of the project's game module. First the scenes a running game can load
// besides its level (prefabs, and scenes content names), each after the scenes it
// names; then `targets` (.sscene or .sworld, relative to the content root), or
// every world and every scene no world holds when there are none. `profile` is a cook
// profile's id. `out` gets one line per scene and per failure.
[[nodiscard]] ProjectCookResult CookProject(ProjectDescriptor& project, std::span<const std::string> targets,
                                            std::string_view profile, LoggingProvider& logging, std::ostream& out);
