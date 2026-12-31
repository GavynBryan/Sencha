#pragma once

#include <authored/AuthoredQueryId.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/AuthoredQueryStatus.h>
#include <ecs/EntityId.h>
#include <authored/AuthoredValue.h>
#include <core/json/JsonValue.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class AuthoredQueryDispatcher;
class GameplayTagRegistry;

// A query with its constant arguments compiled against its declaration. The
// entity arguments a caller fills per call hold nothing until it does.
struct AuthoredQueryCall
{
    AuthoredQueryHandle Query;
    AuthoredArguments Arguments;
};

// `entityArguments` names the arguments left to the caller; each must be an
// Entity argument, and its slot is written to `entitySlots` in the same order.
// `tags` resolves a constant written {"tag": "<name>"}; null for a World that has none.
// Collects every problem before returning false.
[[nodiscard]] bool CompileAuthoredQueryCall(const AuthoredQueryRegistry& registry,
                                            const GameplayTagRegistry* tags,
                                            std::string_view query,
                                            const JsonValue& constants,
                                            std::span<const std::string_view> entityArguments,
                                            std::span<std::size_t> entitySlots,
                                            std::string_view subject,
                                            AuthoredQueryCall& out,
                                            std::vector<std::string>& errors);

// The argument that takes whoever is asking when content names nobody for it: the query's first entity argument
// that must be given. None for a query nobody asks for themselves.
[[nodiscard]] std::optional<std::string_view> AskerArgumentOf(const AuthoredQueryDefinition& query);
// Whether content can write a value of this kind as a query's constant.
[[nodiscard]] bool CanBeConstant(DataFieldKind kind);
// Whether constants are all `query` needs besides whoever is asking.
[[nodiscard]] bool TakesConstantsAlone(const AuthoredQueryDefinition& query);

// The asker argument, unless `constants` states it, or there is no such query.
[[nodiscard]] std::optional<std::string_view> AskerArgumentLeftOpen(const AuthoredQueryRegistry& registry,
                                                                    std::string_view query, const JsonValue& constants);

// A query asked for one entity at a time. One with no asker argument answers every entity alike.
struct AskedQueryCall
{
    AuthoredQueryCall Call;
    std::optional<std::size_t> AskerSlot;
};

[[nodiscard]] bool CompileAskedQueryCall(const AuthoredQueryRegistry& registry, const GameplayTagRegistry* tags,
                                         std::string_view query, const JsonValue& constants, std::string_view subject,
                                         AskedQueryCall& out, std::vector<std::string>& errors);

// Unavailable with nobody to ask for. `arguments` is scratch: kept for one call, asking again allocates nothing.
[[nodiscard]] AuthoredQueryStatus AskFor(const AskedQueryCall& asked, EntityId asker,
                                         const AuthoredQueryDispatcher& queries, AuthoredArguments& arguments,
                                         AuthoredValue& answer);
