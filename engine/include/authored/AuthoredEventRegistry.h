#pragma once

#include <authored/AuthoredCatalog.h>
#include <authored/AuthoredEventId.h>
#include <authored/AuthoredSchema.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// One World's authored events. Metadata only.

// What an event's phrase calls the entity it happens at.
inline constexpr std::string_view kAuthoredEventSource = "source";

struct AuthoredEventDefinition
{
    // e.g. "torch.lit"
    std::string Name;

    std::string DisplayName;
    std::string Description;
    // AuthoredPhrase.h, over its payload and kAuthoredEventSource: what happens, as a clause.
    std::string Phrase;
    std::string Category;

    // Authoring metadata; publishing does not enforce it. Empty for any source.
    std::string SourceComponent;

    // The source entity travels beside the payload, not in it.
    DataFieldSchema Payload = AuthoredRecordRoot();

    // The entity payload field naming who is responsible for the occurrence,
    // or empty. A response's commands carry it as their instigator.
    std::string Instigator;

    // The query that still answers for it once it is past, for an editor to offer
    // whoever could have missed it. Empty where none does.
    std::string AnsweredBy;
};

inline constexpr std::uint16_t kNoAuthoredMember = 0xFFFF;

// Which member of the payload is its instigator, or kNoAuthoredMember.
[[nodiscard]] std::uint16_t InstigatorMemberOf(const AuthoredEventDefinition& event);

struct AuthoredEventCatalogTraits
{
    using Definition = AuthoredEventDefinition;
    using Id = AuthoredEventId;
    using Revision = AuthoredEventRevision;
    using CatalogId = AuthoredEventCatalogId;
    static constexpr std::string_view Noun = "event";

    static void Validate(const AuthoredEventDefinition& definition,
                         std::vector<std::string>& errors);

    static bool ContractsMatch(const AuthoredEventDefinition& left,
                               const AuthoredEventDefinition& right)
    {
        return AuthoredContractsMatch(left.Payload, right.Payload) && left.Instigator == right.Instigator;
    }
};

using AuthoredEventRegistry = AuthoredCatalog<AuthoredEventCatalogTraits>;
using AuthoredEventRegistrationScope = AuthoredRegistrationScope<AuthoredEventCatalogTraits>;
