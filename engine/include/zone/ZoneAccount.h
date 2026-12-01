#pragma once

#include <core/identity/Id.h>

#include <cstddef>
#include <vector>

// What a machine that imports zones as authored is told a zone's import must do differently from its
// cooked scene, by the authority: docs/zone/membership.md, "Client sync".
struct ZoneAccount
{
    // Authored by the zone and absent from it on the authority: destroyed, or held elsewhere. Ascending.
    std::vector<PersistentEntityId> Absent;
    // Authored by another zone and held by this one, each a `moved` gained member's payload.
    std::vector<std::vector<std::byte>> Moved;
    // An account verb's members the receiver was told of that the zone no longer holds. Ascending.
    std::vector<PersistentEntityId> Left;

    friend bool operator==(const ZoneAccount&, const ZoneAccount&) = default;
};

// The ids an account names, both ascending: what a sender compares to tell what changed.
struct ZoneAccountIds
{
    std::vector<PersistentEntityId> Absent;
    std::vector<PersistentEntityId> Moved;

    friend bool operator==(const ZoneAccountIds&, const ZoneAccountIds&) = default;
};
