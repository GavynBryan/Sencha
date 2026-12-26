#include <authored/AuthoredPhrase.h>

#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <utility>
#include <variant>

namespace
{
enum class PhrasePart : std::uint8_t
{
    Text,
    Name,
    Opens,
    Closes,
};

// Calls `use` with each part in turn. False at a brace without its other.
template <typename Use>
bool ForEachPhrasePart(std::string_view phrase, Use&& use)
{
    while (!phrase.empty())
    {
        const std::size_t text = std::min(phrase.find_first_of("{}[]"), phrase.size());
        if (text > 0)
        {
            use(PhrasePart::Text, phrase.substr(0, text));
            phrase.remove_prefix(text);
            continue;
        }
        const std::size_t end = phrase.front() == '{' ? phrase.find('}') : 0;
        if (end == std::string_view::npos || phrase.front() == '}')
            return false;
        if (end > 0)
            use(PhrasePart::Name, phrase.substr(1, end - 1));
        else
            use(phrase.front() == '[' ? PhrasePart::Opens : PhrasePart::Closes, phrase.substr(0, 1));
        phrase.remove_prefix(end + 1);
    }
    return true;
}
} // namespace

std::string SayAuthoredPhrase(std::string_view phrase, const AuthoredPhraseWords& words)
{
    std::string said;
    std::string bracketed;
    bool inBrackets = false;
    bool allGiven = true;
    (void)ForEachPhrasePart(phrase, [&](PhrasePart part, std::string_view text) {
        std::string& into = inBrackets ? bracketed : said;
        switch (part)
        {
        case PhrasePart::Text: into += text; break;
        case PhrasePart::Name:
        {
            const std::optional<std::string> given =
                words(text, inBrackets ? AuthoredPhrasePlace::WhenGiven : AuthoredPhrasePlace::Always);
            into += given.value_or("\xE2\x80\xA6");
            allGiven = allGiven && (given.has_value() || !inBrackets);
            break;
        }
        case PhrasePart::Opens:
            inBrackets = true;
            allGiven = true;
            bracketed.clear();
            break;
        case PhrasePart::Closes:
            if (std::exchange(inBrackets, false) && allGiven)
                said += bracketed;
            break;
        }
    });
    return said;
}

std::vector<AuthoredPhraseName> AuthoredPhraseNamesOf(const DataFieldSchema& fields)
{
    std::vector<AuthoredPhraseName> names;
    for (const DataFieldSchema& field : fields.Children)
        names.push_back({ .Name = field.Key,
                          .MayBeAbsent = !field.Required && std::holds_alternative<std::monostate>(field.Default) });
    return names;
}

void ValidateAuthoredPhrase(std::string_view phrase, const std::vector<AuthoredPhraseName>& names, std::string_view what,
                            std::vector<std::string>& errors)
{
    bool inBrackets = false;
    bool paired = true;
    const bool closed = ForEachPhrasePart(phrase, [&](PhrasePart part, std::string_view text) {
        const bool opens = part == PhrasePart::Opens;
        const bool closes = part == PhrasePart::Closes;
        if ((opens && inBrackets) || (closes && !inBrackets))
            paired = false;
        inBrackets = opens || (inBrackets && !closes);
        if (part != PhrasePart::Name)
            return;
        const auto name = std::ranges::find(names, text, &AuthoredPhraseName::Name);
        if (name == names.end())
            errors.push_back(std::format("'{}': the phrase names '{}', which it does not take", what, text));
        else if (name->MayBeAbsent && !inBrackets)
            errors.push_back(std::format("'{}': '{}' may be left out, so the phrase says it in brackets", what, text));
    });
    if (!closed || !paired || inBrackets)
        errors.push_back(std::format("'{}': the phrase leaves a brace or a bracket open", what));
}
