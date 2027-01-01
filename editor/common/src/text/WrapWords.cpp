#include "text/WrapWords.h"

#include <algorithm>

namespace
{
constexpr std::string_view kEllipsis = "\u2026";

// Of Inter, whose lowercase letters are at most 0.63 of its height, but for m and w, and capitals 0.77 and the rest 1.
constexpr float kCapital = 1.25f;
constexpr float kWide = 1.6f;

bool IsInsideLetter(char byte)
{
    return (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
}

bool IsOneOf(std::string_view letters, char byte)
{
    return letters.find(byte) != std::string_view::npos;
}

float WidthOfByte(char byte)
{
    if (IsInsideLetter(byte))
        return 0.0f;
    if (static_cast<unsigned char>(byte) >= 0x80 || IsOneOf("mwMW@%", byte))
        return kWide;
    if ((byte >= 'A' && byte <= 'Z') || IsOneOf("+<=>~&$#04", byte))
        return kCapital;
    return 1.0f;
}

bool IsDigit(char byte)
{
    return byte >= '0' && byte <= '9';
}

// "3" or "0.5", before `end`, but not "room3".
bool EndsInNumber(std::string_view text, std::size_t end)
{
    const std::string_view word = text.substr(0, end).substr(text.substr(0, end).rfind(' ') + 1);
    return !word.empty() && IsDigit(word.back()) && word.find_first_not_of("0123456789.-") == std::string_view::npos;
}

// Not where a number would lose its units, or what it is compared by its number: "\u2264 3 s".
bool BreaksAt(std::string_view text, std::size_t space)
{
    if (space == 0 || space + 1 == text.size())
        return true;
    const char after = text[space + 1];
    return !(EndsInNumber(text, space) && after != ' ') && !(IsInsideLetter(text[space - 1]) && IsDigit(after));
}

// Where a line of `text` ends: all of it, or before the last word begun, or inside the only one.
std::size_t LineEnd(std::string_view text, float length)
{
    float across = 0.0f;
    std::size_t lastSpace = 0;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == ' ' && BreaksAt(text, i))
            lastSpace = i;
        across += WidthOfByte(text[i]);
        if (across <= length || i == 0 || IsInsideLetter(text[i]))
            continue;
        return lastSpace > 0 ? lastSpace : i;
    }
    return text.size();
}

std::string_view WithoutSpacesAround(std::string_view text)
{
    text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
    return text.substr(0, text.find_last_not_of(' ') + 1);
}
} // namespace

float LettersAcross(std::string_view text)
{
    float across = 0.0f;
    for (const char byte : text)
        across += WidthOfByte(byte);
    return across;
}

std::vector<std::string> WrapWords(std::string_view text, float length, std::size_t most)
{
    std::vector<std::string> lines;
    text = WithoutSpacesAround(text);
    while (!text.empty() && lines.size() < most)
    {
        std::size_t end = LineEnd(text, length);
        const bool isCut = end < text.size() && lines.size() + 1 == most;
        if (isCut)
            end = LineEnd(text, length - LettersAcross(kEllipsis));
        lines.emplace_back(WithoutSpacesAround(text.substr(0, end)));
        if (isCut)
            lines.back() += kEllipsis;
        text = WithoutSpacesAround(text.substr(end));
    }
    return lines;
}
