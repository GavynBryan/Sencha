#pragma once

#include <authored/AuthoredValue.h>
#include <core/identity/Id.h>
#include <ecs/EntityId.h>
#include <net/NetProtocol.h>
#include <net/ReplicationSnapshot.h>
#include <world/identity/PersistableRef.h>

#include <cstddef>
#include <cstdint>
#include <functional>

class GameplayTagRegistry;

inline constexpr std::size_t kNetMaxValueTextBytes = 256;
// Of a list, or members of a record, and how deep one may be inside another.
inline constexpr std::size_t kNetMaxValueElements = 64;
inline constexpr std::uint8_t kNetMaxValueDepth = 3;

// How a machine's entities and tags are named on the wire. IdOf is invalid for an entity with no wire identity, which
// WillBeNamed says is coming, and EntityOf for an identity this machine holds no entity for. Find says what
// became of the entity with an identity: only one that content gave means the same on another machine.
struct NetWireNames
{
    const GameplayTagRegistry* Tags = nullptr;
    std::function<NetEntityId(EntityId)> IdOf = nullptr;
    std::function<bool(EntityId)> WillBeNamed = nullptr;
    std::function<EntityId(NetEntityId)> EntityOf = nullptr;
    std::function<FoundEntity(PersistentEntityId)> Find = nullptr;
};

enum class NetEncodeResult : std::uint8_t
{
    Ok,
    // It names an entity that has no wire identity yet and gains one when it is first published.
    Unnamed,
    // Too long or too deep, or holding what never travels: a tag no other machine can look up, or an entity none is
    // ever told of or that is not here to be named, where it is not to be left out.
    Unsendable,
};

enum class NetDecodeResult : std::uint8_t
{
    Ok,
    Malformed,
    // Well formed, but names an entity or a tag this machine does not have, such as one in a zone it has not loaded.
    Unknown,
};

[[nodiscard]] NetEncodeResult NetWriteAuthoredValue(NetWriter& writer, const NetWireNames& names,
                                                    const AuthoredValue& value, bool omitUnreplicated);
// What is Unknown reads as no entity, or no tag.
[[nodiscard]] NetDecodeResult NetReadAuthoredValue(NetReader& reader, const NetWireNames& names, AuthoredValue& out);
