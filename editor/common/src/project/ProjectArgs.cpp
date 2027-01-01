#include "project/ProjectArgs.h"

#include <core/console/CommandLineFlags.h>

#include <cstdlib>
#include <vector>

std::optional<std::string> TakeProjectPath(int& argc, char** argv)
{
    const std::vector<std::string> named = TakeFlagValues(argc, argv, "--project");
    if (!named.empty() && !named.back().empty())
        return named.back();
    if (const char* fromEnvironment = std::getenv("SENCHA_PROJECT"); fromEnvironment != nullptr && *fromEnvironment != '\0')
        return fromEnvironment;
    return std::nullopt;
}
