#include <authored/AuthoredEventRegistry.h>

#include <authored/AuthoredPhrase.h>

#include <algorithm>
#include <format>

namespace
{
// Hearing an event asks for any of what it carries, or for none of it.
std::vector<AuthoredPhraseName> PhraseNamesOf(const AuthoredEventDefinition& event)
{
    std::vector<AuthoredPhraseName> names = AuthoredPhraseNamesOf(event.Payload);
    for (AuthoredPhraseName& name : names)
        name.MayBeAbsent = true;
    names.push_back({ .Name = std::string(kAuthoredEventSource) });
    return names;
}
} // namespace

void AuthoredEventCatalogTraits::Validate(const AuthoredEventDefinition& definition,
                                          std::vector<std::string>& errors)
{
    if (definition.Payload.Kind != DataFieldKind::Record)
        errors.push_back(std::format("'{}': the payload root is a record", definition.Name));
    else
        ValidateAuthoredField(definition.Payload, definition.Name, errors);
    ValidateAuthoredPhrase(definition.Phrase, PhraseNamesOf(definition), definition.Name, errors);
    if (definition.Instigator.empty())
        return;
    const std::uint16_t instigator = InstigatorMemberOf(definition);
    if (instigator == kNoAuthoredMember || definition.Payload.Children[instigator].Kind != DataFieldKind::Entity)
        errors.push_back(std::format("'{}': the instigator '{}' is not an entity field of the payload",
                                     definition.Name, definition.Instigator));
}

std::uint16_t InstigatorMemberOf(const AuthoredEventDefinition& event)
{
    const std::vector<DataFieldSchema>& fields = event.Payload.Children;
    const auto found = std::ranges::find(fields, event.Instigator, &DataFieldSchema::Key);
    return event.Instigator.empty() || found == fields.end() ? kNoAuthoredMember
                                                             : static_cast<std::uint16_t>(found - fields.begin());
}
