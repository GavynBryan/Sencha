#pragma once

#include <authored/AuthoredOccurrence.h>
#include <core/identity/Id.h>
#include <core/json/JsonValue.h>

class World;

// An event someone kept, as a save holds it: its name, where it happened, and its payload by the names of its fields.
[[nodiscard]] JsonValue SavedFormOfOccurrence(const AuthoredOccurrence& occurrence, PersistentEntityId source,
                                              const World& world);

struct RecalledOccurrence
{
    // Empty when the event is no longer declared, or no longer takes this payload. Entities in it that
    // are not in the world yet go by their identity.
    HeldOccurrence Occurrence;
    PersistentEntityId Source;
};

// Nobody hears it: it is for whoever had kept it.
[[nodiscard]] RecalledOccurrence OccurrenceFromSavedForm(const JsonValue& saved, AuthoredOccurrencePool& pool,
                                                         const World& world);
