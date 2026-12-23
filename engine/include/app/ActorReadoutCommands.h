#pragma once

#include <core/console/ConsoleTypes.h>

#include <span>
#include <string>

class ConsoleService;
class Engine;
class World;

// What an actor holds, for the developer console: the read-outs the verb and
// query commands cannot give (docs/gameplay/authored-api.md, "From the console").
// `args` is "[entity]", the entity as ConsoleEntity reads it; @me when left out.

// Every grant -- ability, key, kind, source, parameters -- and what is running.
[[nodiscard]] ConsoleResult RunAbilityListCommand(const World& world, std::span<const std::string> args);
// Every attribute's base and current value.
[[nodiscard]] ConsoleResult RunAttributeListCommand(const World& world, std::span<const std::string> args);

// ability.list and attribute.list, reading the engine's World.
void RegisterActorReadoutCommands(ConsoleService& console, Engine& engine);
