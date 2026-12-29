#include "presenters/VerbChoiceRows.h"

#include "text/TextFilterMatch.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace
{
// Choices beyond this many are worth narrowing by typing.
constexpr std::size_t kChoicesUnfiltered = 6;
} // namespace

std::vector<UiRow> VerbChoiceRows(const PropertyVerb& verb, std::string_view typed)
{
    std::vector<UiRow> rows;
    for (std::size_t i = 0; i < verb.Choices.size(); ++i)
    {
        const std::string& choice = verb.Choices[i];
        if (!TextFilterMatch(choice, typed))
            continue;
        UiRow row{ choice.empty() ? std::string("None") : choice, "",
                   i < verb.ChoiceNotes.size() ? verb.ChoiceNotes[i] : std::string{} };
        row.Key = i < verb.ChoiceKeys.size() ? verb.ChoiceKeys[i] : choice;
        rows.push_back(std::move(row));
    }
    const auto isTyped = [typed](const std::string& choice) {
        return choice.size() == typed.size() && TextFilterMatch(choice, typed);
    };
    if (verb.TakesNewName && !typed.empty() && std::ranges::none_of(verb.Choices, isTyped))
    {
        UiRow row{ std::string(typed), "", "As typed" };
        row.Key = std::string(typed);
        rows.push_back(std::move(row));
    }
    return rows;
}

bool IsTypedInto(const PropertyVerb& verb)
{
    return verb.TakesNewName || verb.Choices.size() > kChoicesUnfiltered;
}

std::string_view TypingHint(const PropertyVerb& verb)
{
    return verb.TakesNewName ? "Type to narrow, or a new name" : "Type to narrow";
}
