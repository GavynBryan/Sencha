#pragma once

#include <app/HostArguments.h>
#include <app/LaunchDescriptor.h>
#include <core/config/EngineConfig.h>

#include <functional>

class Engine;
class Game;

// How a process that runs `game` is configured: docs/gameplay/launch.md, "Who decides what".
[[nodiscard]] EngineConfig ConfigureGameHost(Game& game, const LaunchDescriptor& launch, const HostArguments& arguments);

// Runs the game a launch names until it ends, and returns what the process should. What is wrong
// with the launch goes to standard error. `beforeRun` is handed the engine before the game sees it,
// for the systems a host adds of its own.
int RunGameHost(const LaunchDescriptor& launch, int argc, char** argv,
                const std::function<void(Engine&)>& beforeRun = {});
