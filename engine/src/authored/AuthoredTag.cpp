#include <authored/AuthoredTag.h>

#include <gameplay_tags/GameplayTagRegistry.h>

#include <format>

bool CompileAuthoredTag(std::string_view name,
                        const GameplayTagRegistry* tags,
                        std::string_view subject,
                        std::string_view path,
                        AuthoredValue& out,
                        std::vector<std::string>& errors)
{
    if (tags == nullptr)
    {
        errors.push_back(std::format("{} argument '{}': this World has no gameplay tag vocabulary to resolve "
                                     "the tag against", subject, path));
        return false;
    }
    const GameplayTagId tag = tags->FindTag(name);
    if (!tag.IsValid())
    {
        errors.push_back(std::format("{} argument '{}': '{}' is not a tag this World declares", subject, path, name));
        return false;
    }
    out = AuthoredValue::Tag(tag);
    return true;
}
