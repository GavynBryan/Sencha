#include "DevelopmentLaunch.h"

#include <core/console/CommandLineFlags.h>

#include <system_error>
#include <utility>
#include <vector>

namespace
{
    std::optional<LaunchDescriptor> ReadIfThere(const std::filesystem::path& file, std::string& error)
    {
        std::error_code ec;
        if (!std::filesystem::exists(file, ec))
            return LaunchDescriptor{};
        std::optional<LaunchDescriptor> launch = ReadLaunchDescriptor(file, error);
        if (!launch.has_value())
            error = "'" + file.string() + "': " + error;
        return launch;
    }
}

std::optional<LaunchDescriptor> DescribeDevelopmentLaunch(const std::filesystem::path& file, int& argc, char** argv,
                                                          std::string& error)
{
    std::optional<LaunchDescriptor> launch = ReadIfThere(file, error);
    if (!launch.has_value())
        return std::nullopt;
    if (const std::vector<std::string> modules = TakeFlagValues(argc, argv, "--game"); !modules.empty())
        launch->Module = modules.back();
    if (std::vector<std::string> roots = TakeFlagValues(argc, argv, "--content-root"); !roots.empty())
        launch->ContentRoots = std::move(roots);
    if (launch->Module.empty())
    {
        error = "no game to run: pass --game <module>, and --content-root <folder or package> for each place its "
                "content is in, or put a launch descriptor at '" + file.string() + "'";
        return std::nullopt;
    }
    return launch;
}
