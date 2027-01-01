#include <app/HostArguments.h>

#include <core/console/CommandLineFlags.h>

#include <vector>

namespace
{
    std::optional<std::string> TakeLastValue(int& argc, char** argv, const char* flag)
    {
        const std::vector<std::string> values = TakeFlagValues(argc, argv, flag);
        return values.empty() ? std::nullopt : std::optional(values.back());
    }

    std::string ResolveUserRoot(const std::optional<std::string>& named, std::string_view otherwise)
    {
        if (named.has_value())
            return *named == "none" ? std::string{} : *named;
        return std::string(otherwise);
    }
}

HostArguments TakeHostArguments(int& argc, char** argv)
{
    HostArguments taken;
    taken.Settings = TakeLastValue(argc, argv, "--settings");
    taken.Saves = TakeLastValue(argc, argv, "--saves");
    taken.Logs = TakeLastValue(argc, argv, "--logs");
    taken.Headless = TakeFlag(argc, argv, "--headless");
    return taken;
}

std::string ResolveSettingsRoot(const HostArguments& arguments, std::string_view platformRoot)
{
    return ResolveUserRoot(arguments.Settings, arguments.Headless ? std::string_view{} : platformRoot);
}

std::string ResolveSavesRoot(const HostArguments& arguments, std::string_view platformRoot)
{
    return ResolveUserRoot(arguments.Saves, arguments.Headless ? std::string_view{} : platformRoot);
}

std::string ResolveLogRoot(const HostArguments& arguments, std::string_view platformRoot)
{
    return ResolveUserRoot(arguments.Logs, platformRoot);
}
