#pragma once

#include <app/HostArguments.h>
#include <app/LaunchDescriptor.h>
#include <core/config/EngineConfig.h>

#include <functional>
#include <string>
#include <string_view>

class Engine;
class Game;

void PrintHostFailure(const std::string& why);

// What a program that runs games brings of its own.
struct HostProgram
{
    // Names the build when the launch does not.
    std::string Build{};
    // Handed the engine before the game sees it, for systems the program adds.
    std::function<void(Engine&)> BeforeRun{};
    // Told why a game did not start, or that it ended with an error.
    std::function<void(const std::string& why)> ReportFailure = PrintHostFailure;
};

// How a process that runs `game` is configured: docs/gameplay/launch.md, "Who decides what".
[[nodiscard]] EngineConfig ConfigureGameHost(Game& game, const LaunchDescriptor& launch, const HostArguments& arguments,
                                             std::string_view programBuild = {});

// Runs the game a launch names until it ends, and returns what the process should. `argc` and
// `argv` are what TakeHostArguments left, which is the console's.
int RunGameHost(const LaunchDescriptor& launch, const HostArguments& arguments, int argc, char** argv,
                const HostProgram& program = {});
