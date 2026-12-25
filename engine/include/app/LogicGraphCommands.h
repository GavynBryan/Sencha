#pragma once

#include <core/console/ConsoleTypes.h>

#include <span>
#include <string>

class ConsoleService;
class Engine;
class LogicGraphSystem;
class World;

// What the logic graphs running in a World are doing, for the developer console.
// `args` is "[entity]", the entity as ConsoleEntity reads it; every graph when left out.

// What each is in the middle of, and what it waits for.
[[nodiscard]] ConsoleResult RunGraphWaitingCommand(LogicGraphSystem& graphs, const World& world,
                                                   std::span<const std::string> args);
// The last things each did, oldest first.
[[nodiscard]] ConsoleResult RunGraphHistoryCommand(const LogicGraphSystem& graphs, const World& world,
                                                   std::span<const std::string> args);

// graph.waiting and graph.history, reading the engine's World.
void RegisterLogicGraphCommands(ConsoleService& console, Engine& engine);
