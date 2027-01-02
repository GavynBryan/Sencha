#include <app/ShippedGame.h>

#include <app/GameHost.h>
#include <app/LaunchDescriptor.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#endif

namespace
{
#ifdef _WIN32
    void WriteToParentConsole(DWORD stream, std::FILE* file)
    {
        if (GetFileType(GetStdHandle(stream)) == FILE_TYPE_UNKNOWN)
            (void)std::freopen("CONOUT$", "w", file);
    }

    // Windows gives a program that is no console program none of the one it was started from.
    void JoinParentConsole()
    {
        if (!AttachConsole(ATTACH_PARENT_PROCESS))
            return;
        WriteToParentConsole(STD_OUTPUT_HANDLE, stdout);
        WriteToParentConsole(STD_ERROR_HANDLE, stderr);
    }
#else
    void JoinParentConsole() {}
#endif
}

int RunShippedGame(std::string_view build, int argc, char** argv)
{
    JoinParentConsole();
    const std::span<char*> words(argv, static_cast<std::size_t>(argc));
    const bool attended = std::ranges::find(words, std::string_view("--headless")) == words.end();
    const std::string program = words.empty() ? "Sencha" : std::filesystem::path(words.front()).stem().string();
    const auto report = [&](const std::string& why) {
        PrintLaunchFailure(why);
        if (attended)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, program.c_str(), why.c_str(), nullptr);
    };

    std::string error;
    const std::optional<LaunchDescriptor> launch = ReadLaunchDescriptor(LaunchDescriptorFile(), error);
    if (!launch.has_value())
    {
        report(error);
        return 2;
    }
    return RunGameHost(*launch, argc, argv, { .Build = std::string(build), .ReportFailure = report });
}
