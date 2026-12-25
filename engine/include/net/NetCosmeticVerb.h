#pragma once

#include <authored/AuthoredValue.h>
#include <authored/VerbInvocation.h>
#include <ecs/EntityId.h>
#include <net/NetProtocol.h>
#include <net/ReplicationSnapshot.h>
#include <world/GravityFrame.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

class GameplayTagRegistry;
class VerbDispatcher;
struct VerbDefinition;

inline constexpr std::size_t kNetMaxVerbNameBytes = 64;
inline constexpr std::size_t kNetMaxVerbArguments = 16;
inline constexpr std::size_t kNetMaxVerbTextBytes = 256;

// One cosmetic verb the authority ran, for every other machine to run too.
struct NetCosmeticVerb
{
    std::string Verb;
    AuthoredArguments Arguments;
    // The frame the verb was shown with on the authority, and is shown with here.
    ::GravityFrame GravityFrame{};
};

// How a machine's entities and tags are named on the wire. IdOf is invalid for an entity with no wire identity, which
// WillBeNamed says is coming, and EntityOf for an identity this machine holds no entity for. An entity held by its
// persistent identity travels as that and is resolved when the verb runs.
struct NetVerbNames
{
    const GameplayTagRegistry* Tags = nullptr;
    std::function<NetEntityId(EntityId)> IdOf = nullptr;
    std::function<bool(EntityId)> WillBeNamed = nullptr;
    std::function<EntityId(NetEntityId)> EntityOf = nullptr;
};

enum class NetVerbEncode : std::uint8_t
{
    Ok,
    // It names an entity that has no wire identity yet and gains one when it is first published.
    Unnamed,
    // Too long, or holding what never travels: a record, an array, a tag no other machine can look up, a gravity frame
    // that is not finite, or an entity none is ever told of, where the argument does not say to leave it out.
    Unsendable,
};

// An entity no other machine is ever told of is left out where its argument is OmitUnreplicated. A gravity frame is
// written only where it tilts up (GravityFrameToldToEffect). A verb without one is shown falling the World's way.
[[nodiscard]] NetVerbEncode NetEncodeCosmeticVerb(const VerbDefinition& verb, const AuthoredArguments& arguments,
                                                  const GravityFrame& gravityFrame, const NetVerbNames& names,
                                                  NetWriter& out);

enum class NetVerbDecode : std::uint8_t
{
    Ok,
    Malformed,
    // Well formed, but names an entity or a tag this machine does not have, such as one in a zone it has not loaded.
    Unknown,
};

[[nodiscard]] NetVerbDecode NetDecodeCosmeticVerb(std::span<const std::byte> bytes, const NetVerbNames& names,
                                                  NetCosmeticVerb& out);

// A CosmeticVerb payload: the authority's tick when it was sent, then each encoded verb to the end.
struct NetCosmeticVerbBatch
{
    std::uint64_t Tick = 0;
    std::vector<std::vector<std::byte>> Verbs;
};

[[nodiscard]] bool NetDecodeCosmeticVerbBatch(std::span<const std::byte> payload, NetCosmeticVerbBatch& out);

// Runs what arrived. Refuses anything but an instant cosmetic verb whose arguments fit what it declares, so an
// authority can make this machine present something and never change its game.
[[nodiscard]] VerbAdmission NetRunCosmeticVerb(const NetCosmeticVerb& verb, VerbDispatcher& dispatcher);
