#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct DataFieldSchema;

// How a declared thing is said, with what it is given by name: "Launch {target} along {direction}[ at {speed}]".
// What is in brackets is said only when each name in it was given. docs/gameplay/authored-api.md, "Phrases".

enum class AuthoredPhrasePlace : std::uint8_t
{
    // Said whatever was given.
    Always,
    // In brackets.
    WhenGiven,
};

// What a name stands for; none when it was not given.
using AuthoredPhraseWords = std::function<std::optional<std::string>(std::string_view name, AuthoredPhrasePlace place)>;

// A name said always that stands for nothing is said as an ellipsis.
[[nodiscard]] std::string SayAuthoredPhrase(std::string_view phrase, const AuthoredPhraseWords& words);

struct AuthoredPhraseName
{
    std::string Name;
    // Nothing need be given for it, so it can only be said in brackets.
    bool MayBeAbsent = false;
};

// One for each field of a record. A field with a default always has something to say.
[[nodiscard]] std::vector<AuthoredPhraseName> AuthoredPhraseNamesOf(const DataFieldSchema& fields);
// Reports a brace or bracket left open, a name there is none of, and one that may be absent said always.
void ValidateAuthoredPhrase(std::string_view phrase, const std::vector<AuthoredPhraseName>& names, std::string_view what,
                            std::vector<std::string>& errors);
