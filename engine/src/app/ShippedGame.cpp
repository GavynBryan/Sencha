#include <app/ShippedGame.h>

#include <app/GameHost.h>
#include <app/HostArguments.h>
#include <app/LaunchDescriptor.h>

#include <SDL3/SDL.h>

#include <filesystem>
#include <optional>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#endif

namespace
{
#ifdef _WIN32
    bool LeadsNowhere(DWORD stream)
    {
        return GetFileType(GetStdHandle(stream)) == FILE_TYPE_UNKNOWN;
    }

    // A windowed program is not connected to the console it was started from until it asks to be.
    void JoinParentConsole()
    {
        // Asked first: attaching connects what led nowhere, and the C library is not told.
        const bool reopenOutput = LeadsNowhere(STD_OUTPUT_HANDLE);
        const bool reopenErrors = LeadsNowhere(STD_ERROR_HANDLE);
        if (!AttachConsole(ATTACH_PARENT_PROCESS))
            return;
        if (reopenOutput)
            (void)std::freopen("CONOUT$", "w", stdout);
        if (reopenErrors)
            (void)std::freopen("CONOUT$", "w", stderr);
    }
#else
    void JoinParentConsole() {}
#endif
}

int RunShippedGame(std::string_view build, int argc, char** argv)
{
    JoinParentConsole();
    const std::string title = argc > 0 ? std::filesystem::path(argv[0]).stem().string() : "Sencha";
    const HostArguments arguments = TakeHostArguments(argc, argv);
    const auto report = [&](const std::string& why) {
        PrintHostFailure(why);
        if (!arguments.Headless)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), why.c_str(), nullptr);
    };

    std::string error;
    const std::optional<LaunchDescriptor> launch = ReadLaunchDescriptor(LaunchDescriptorFile(), error);
    if (!launch.has_value())
    {
        report(error);
        return 2;
    }
    return RunGameHost(*launch, arguments, argc, argv, { .Build = std::string(build), .ReportFailure = report });
}
