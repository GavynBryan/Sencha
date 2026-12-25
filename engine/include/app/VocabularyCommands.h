#pragma once

#include <core/console/ConsoleTypes.h>
#include <ecs/EntityId.h>

#include <span>
#include <string>
#include <string_view>

class AuthoredQueryDispatcher;
class ConsoleService;
class Engine;
class VerbDispatcher;
class World;

// One World's catalogs and the dispatchers bound to it. docs/gameplay/authored-api.md, "From the console".
struct VocabularyConsoleTarget
{
    World& Entities;
    VerbDispatcher* Verbs = nullptr;
    const AuthoredQueryDispatcher* Queries = nullptr;
};

// How a console line names the entity this machine controls.
inline constexpr std::string_view kConsoleSelf = "@me";

// The living entity `text` names: @me (the entity this machine controls),
// index:generation, or a persistent id. Invalid when it names none.
[[nodiscard]] EntityId ConsoleEntity(const World& world, std::string_view text);
// The one entity of a command that takes "[entity]", @me when left out. Invalid when there is none, and
// `refusal` says why.
[[nodiscard]] EntityId ConsoleEntityArgument(const World& world, std::span<const std::string> args,
                                             std::string_view usage, ConsoleResult& refusal);

// `args` is "<verb> [key=value ...]".
[[nodiscard]] ConsoleResult RunVerbCommand(const VocabularyConsoleTarget& target, std::span<const std::string> args);
// `args` is "<query> [key=value ...]".
[[nodiscard]] ConsoleResult RunQueryCommand(const VocabularyConsoleTarget& target, std::span<const std::string> args);

// The verb and query commands, acting on the engine's World and dispatchers.
void RegisterVocabularyCommands(ConsoleService& console, Engine& engine);
