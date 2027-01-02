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
        if (!std::filesystem::exists(file, ec) && !ec)
            return LaunchDescriptor{};
        return ReadLaunchDescriptor(file, error);
    }

    // The last value of `flag` replaces `value`.
    void TakeInto(std::string& value, int& argc, char** argv, const char* flag)
    {
        if (std::vector<std::string> given = TakeFlagValues(argc, argv, flag); !given.empty())
            value = std::move(given.back());
    }

    bool TakeIdentity(LaunchDescriptor& launch, int& argc, char** argv, std::string& error)
    {
        EngineAppConfig app = launch.App.value_or(EngineAppConfig{});
        TakeInto(app.Id, argc, argv, "--app-id");
        TakeInto(app.Name, argc, argv, "--app-name");
        TakeInto(app.Version, argc, argv, "--app-version");
        if (app.Id.empty())
            return true;
        if (!IsApplicationId(app.Id))
        {
            error = "--app-id names a folder, so it is lower-case letters, digits and single dashes, and '" + app.Id
                + "' is not";
            return false;
        }
        launch.App = std::move(app);
        return true;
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
    if (!TakeIdentity(*launch, argc, argv, error))
        return std::nullopt;
    if (launch->Module.empty())
    {
        error = "no game to run: pass --game <module>, and --content-root <folder or package> for each place its "
                "content is in, or write a launch.json beside this program";
        return std::nullopt;
    }
    return launch;
}
