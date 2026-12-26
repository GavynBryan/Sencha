#pragma once

#include <authored/AuthoredValue.h>
#include <authored/VerbBinding.h>
#include <authored/VerbInvocation.h>
#include <authored/VerbRegistry.h>
#include <net/NetAuthoredValue.h>
#include <net/NetProtocol.h>
#include <world/GravityFrame.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

class VerbDispatcher;

inline constexpr std::size_t kNetMaxVerbNameBytes = 64;
inline constexpr std::size_t kNetMaxVerbArguments = 16;

// One cosmetic verb the authority ran, for every other machine to run too.
struct NetCosmeticVerb
{
    std::string Verb;
    AuthoredArguments Arguments;
    // The frame the verb was shown with on the authority, and is shown with here.
    ::GravityFrame GravityFrame{};
};

// An entity no other machine is ever told of is left out where its argument is OmitUnreplicated. A gravity frame is
// written only where it turns anything, and one that is not finite is Unsendable. A verb without one is shown falling
// the World's way.
[[nodiscard]] NetEncodeResult NetEncodeCosmeticVerb(const VerbDefinition& verb, const AuthoredArguments& arguments,
                                                    const GravityFrame& gravityFrame, const NetWireNames& names,
                                                    NetWriter& out);

[[nodiscard]] NetDecodeResult NetDecodeCosmeticVerb(std::span<const std::byte> bytes, const NetWireNames& names,
                                                  NetCosmeticVerb& out);

// A CosmeticVerb payload: the authority's tick when it was sent, then each encoded verb to the end.
struct NetCosmeticVerbBatch
{
    std::uint64_t Tick = 0;
    std::vector<std::vector<std::byte>> Verbs;
};

[[nodiscard]] bool NetDecodeCosmeticVerbBatch(std::span<const std::byte> payload, NetCosmeticVerbBatch& out);

// What runs or takes `verb` here. Accepted only for a cosmetic verb of that kind whose arguments fit what it declares,
// so an authority can make this machine present something and never change its game.
[[nodiscard]] VerbAdmission NetBindCosmeticVerb(const NetCosmeticVerb& verb, VerbKind kind, const VerbRegistry& verbs,
                                                CompiledVerbBinding& out);

// Runs what arrived. It must be instant.
[[nodiscard]] VerbAdmission NetRunCosmeticVerb(const NetCosmeticVerb& verb, VerbDispatcher& dispatcher);
