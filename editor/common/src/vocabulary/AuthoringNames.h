#pragma once

#include "vocabulary/ReadableValues.h"

#include <authored/AuthoredEventRegistry.h>
#include <authored/AuthoredQueryRegistry.h>
#include <authored/VerbRegistry.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>

class World;

// What authored logic may name where it stands.
struct AuthoringNames
{
    const VerbRegistry* Verbs = nullptr;
    const AuthoredQueryRegistry* Queries = nullptr;
    const AuthoredEventRegistry* Events = nullptr;
    // In the order they are offered, the queries among them.
    std::vector<ReadableSource> Sources;
    // A value may be a placed entity: not in an asset, which is in no level.
    bool PlacedEntities = false;
    // A direction may be given in an entity's frame.
    bool Frames = true;
    // The port a new entity value starts at, such as whoever caused the occurrence; empty for the first
    // entity there is.
    std::string StartsAt;

    [[nodiscard]] const VerbDefinition* Verb(std::string_view name) const
    {
        return Verbs != nullptr ? Verbs->Get(Verbs->Find(name)) : nullptr;
    }
    [[nodiscard]] const AuthoredQueryDefinition* Query(std::string_view name) const
    {
        return Queries != nullptr ? Queries->Get(Queries->Find(name)) : nullptr;
    }
    [[nodiscard]] const AuthoredEventDefinition* Event(std::string_view name) const
    {
        return Events != nullptr ? Events->Get(Events->Find(name)) : nullptr;
    }
    [[nodiscard]] const ReadableSource* Source(std::string_view member) const;
};

// What `world` declares, and `names` to read.
[[nodiscard]] AuthoringNames AuthoringNamesOf(const World& world, std::span<const AuthoredName> names);
