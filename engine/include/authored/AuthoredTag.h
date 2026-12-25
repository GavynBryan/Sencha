#pragma once

#include <authored/AuthoredValue.h>

#include <string>
#include <string_view>
#include <vector>

class GameplayTagRegistry;

// The id a World gives the tag content names. `tags` is null for a World that declares none.
// Messages read "<subject> argument '<path>': ...", as a literal's do.
[[nodiscard]] bool CompileAuthoredTag(std::string_view name,
                                      const GameplayTagRegistry* tags,
                                      std::string_view subject,
                                      std::string_view path,
                                      AuthoredValue& out,
                                      std::vector<std::string>& errors);
