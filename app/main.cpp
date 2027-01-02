#include "DevelopmentLaunch.h"

#include <SenchaBuildId.h>
#include <app/GameHost.h>
#ifdef SENCHA_APP_RELOADS_SOURCES
#include <app/Engine.h>
#include <app/EngineSchedule.h>
#include <assets/hotreload/SourceReloadSystem.h>
#endif

#include <cstdio>
#include <optional>
#include <string>

// The development host, which runs any game module: docs/gameplay/launch.md.

namespace
{
    void AddDevelopmentSystems([[maybe_unused]] Engine& engine)
    {
#ifdef SENCHA_APP_RELOADS_SOURCES
        engine.Schedule().Register<SourceReloadSystem>(engine);
#endif
    }
}

int main(int argc, char** argv)
{
    std::string error;
    const std::optional<LaunchDescriptor> launch =
        DescribeDevelopmentLaunch(LaunchDescriptorFile(), argc, argv, error);
    if (!launch.has_value())
    {
        PrintHostFailure(error);
        return 2;
    }
    if (launch->ContentRoots.empty())
        std::fputs("Sencha: the launch names no content root, so only the engine's own content is mounted\n", stderr);
    const HostArguments arguments = TakeHostArguments(argc, argv);
    return RunGameHost(*launch, arguments, argc, argv, { .Build = SENCHA_BUILD_ID, .BeforeRun = AddDevelopmentSystems });
}
