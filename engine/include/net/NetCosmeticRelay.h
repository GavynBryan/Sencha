#pragma once

#include <authored/CosmeticVerbLog.h>
#include <authored/VerbRegistry.h>
#include <core/logging/RepeatedFailureLog.h>
#include <net/NetChannel.h>
#include <net/NetCosmeticVerb.h>
#include <net/NetSession.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Logger;

// How long the authority keeps a verb it cannot send yet, and how late one may arrive and still run.
inline constexpr double kNetCosmeticWaitSeconds = 0.5;
inline constexpr double kNetCosmeticLateSeconds = 1.0;
// A peer with this much of its reliable window taken gets no cosmetic verbs, so they never take the room
// its zones and cvars need.
inline constexpr std::size_t kNetCosmeticReliableShare = kNetReliableWindow / 2;

struct NetSimulationTick
{
    std::uint64_t Index = 0;
    double SecondsPerTick = 0.0;
};

// Carries the cosmetic verbs the authority's own producers run to every other machine, once each.
// docs/gameplay/responses.md, "Authority and the network".
class NetCosmeticRelay
{
public:
    struct SentTotals
    {
        std::uint64_t Verbs = 0;
        // The log, or what waits for room, was full.
        std::uint64_t OverLimit = 0;
        // Waited kNetCosmeticWaitSeconds for room, or for an entity in it to gain a wire identity.
        std::uint64_t Expired = 0;
        std::uint64_t Unsendable = 0;
        // Verbs one peer missed for having no room, counted for each peer.
        std::uint64_t MissedByPeers = 0;

        [[nodiscard]] std::uint64_t Lost() const { return OverLimit + Expired + Unsendable + MissedByPeers; }
    };

    struct ReceivedTotals
    {
        std::uint64_t Run = 0;
        std::uint64_t Late = 0;
        // Named an entity or a tag this machine does not have.
        std::uint64_t Unknown = 0;
        // This machine's own provider, or the verb's contract here, turned it down.
        std::uint64_t Rejected = 0;
    };

    struct PublishStats
    {
        std::size_t BytesQueued = 0;
        std::uint32_t Messages = 0;
    };

    // What the dispatcher fills while this machine is an authority with peers.
    [[nodiscard]] CosmeticVerbLog& Log() { return Pending; }

    // Authority, once a frame before the snapshot: at most one reliable datagram for each peer. What does
    // not fit waits, for kNetCosmeticWaitSeconds. A peer that joins later hears nothing from before it did.
    PublishStats Publish(NetSession& session, const VerbRegistry& verbs, const NetVerbNames& names,
                         NetSimulationTick now);

    // Client. `now` is the authority's, from the newest snapshot applied. False when the payload is malformed.
    [[nodiscard]] bool Receive(std::span<const std::byte> payload, VerbDispatcher& verbs, const NetVerbNames& names,
                               NetSimulationTick now);

    // Once a frame; logs when verbs start being lost, and when that has stopped.
    void ReportLosses(Logger& log);

    // Encoded and waiting for room; at most CosmeticVerbLog::kCapacity.
    [[nodiscard]] std::size_t WaitingForRoom() const { return Encoded.size(); }
    [[nodiscard]] const SentTotals& Sent() const { return SentSums; }
    [[nodiscard]] const ReceivedTotals& Received() const { return ReceivedSums; }
    void Reset() { *this = NetCosmeticRelay{}; }

private:
    struct EncodedVerb
    {
        std::uint64_t Tick = 0;
        std::vector<std::byte> Bytes;
    };

    // Moves each logged verb that can be named into Encoded, while the identities of what died this tick are known.
    void Encode(const VerbRegistry& verbs, const NetVerbNames& names, NetSimulationTick now);
    // Moves the oldest encoded verbs into the batch, as many as fit. Answers how many.
    std::uint32_t Pack(NetSimulationTick now, NetWriter& batch);

    CosmeticVerbLog Pending;
    std::vector<EncodedVerb> Encoded;
    SentTotals SentSums;
    ReceivedTotals ReceivedSums;
    std::uint64_t LossesReported = 0;
    RepeatedFailureLog Losing{ 120 };
};
