#include <core/text/JoinText.h>

std::string JoinText(std::span<const std::string> parts, std::string_view separator)
{
    std::string text;
    for (const std::string& part : parts)
    {
        if (&part != parts.data())
            text += separator;
        text += part;
    }
    return text;
}
