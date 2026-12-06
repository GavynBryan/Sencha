#pragma once

#include <ecs/ComponentId.h>

#include <bitset>

using ArchetypeSignature = std::bitset<MaxComponents>;

inline bool SignatureMatches(
    const ArchetypeSignature& entitySig,
    const ArchetypeSignature& required,
    const ArchetypeSignature& excluded)
{
    return (entitySig & required) == required &&
           (entitySig & excluded).none();
}
