#pragma once

#include <authored/AuthoredQueryRegistry.h>
#include <authored/VerbRegistry.h>
#include <logic/VerbSequence.h>

#include <span>
#include <string_view>

// What a sequence may name where it stands.
struct VerbSequenceVocabulary
{
    const VerbRegistry* Verbs = nullptr;
    const AuthoredQueryRegistry* Queries = nullptr;
    std::span<const SequencePort> Ports;
    // The entity port a new command or condition starts aimed at -- whoever
    // caused the occurrence; empty for the first entity port.
    std::string_view StartingPort;

    [[nodiscard]] const VerbDefinition* Verb(std::string_view name) const
    {
        return Verbs != nullptr ? Verbs->Get(Verbs->Find(name)) : nullptr;
    }
    [[nodiscard]] const AuthoredQueryDefinition* Query(std::string_view name) const
    {
        return Queries != nullptr ? Queries->Get(Queries->Find(name)) : nullptr;
    }
};
