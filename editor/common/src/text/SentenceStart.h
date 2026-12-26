#pragma once

#include <cctype>
#include <string>

// Text with its first letter a capital, as a heading, a name or a sentence begins.
[[nodiscard]] inline std::string SentenceStart(std::string text)
{
    if (!text.empty())
        text.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(text.front())));
    return text;
}
