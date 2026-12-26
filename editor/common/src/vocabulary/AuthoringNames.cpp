#include "vocabulary/AuthoringNames.h"

#include <authored/WorldVocabulary.h>

#include <algorithm>

const ReadableSource* AuthoringNames::Source(std::string_view member) const
{
    const auto found =
        std::ranges::find_if(Sources, [member](const ReadableSource& source) { return source.Kind->Member == member; });
    return found != Sources.end() ? &*found : nullptr;
}

AuthoringNames AuthoringNamesOf(const World& world, std::span<const AuthoredName> names)
{
    AuthoringNames found{ .Verbs = FindVerbRegistry(world),
                          .Queries = FindAuthoredQueryRegistry(world),
                          .Events = FindAuthoredEventRegistry(world),
                          .Sources = ReadableNames(names),
                          .StartsAt = {} };
    if (found.Queries != nullptr)
        found.Sources.push_back(ReadableQueries(*found.Queries));
    return found;
}
