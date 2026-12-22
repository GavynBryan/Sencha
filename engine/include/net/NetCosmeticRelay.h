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

class Logger;

// How long the authority keeps a verb it cannot send yet, and how late one may arrive and still run.
inline constexpr double kNetCosmeticWaitSeconds = 0.5;
inline constexpr double kNetCosmeticLateSeconds = 1.0;
// A peer with this many reliable datagrams unacknowledged gets no cosmetic verbs, so they never take the room
// its zones and cvars need.
inline constexpr std::size_t kNetCosmeticReliableShare = kNetReliableWindow / 2;

struct NetSimulationTick
{
    std::uint64_t Index = 0;
    double Seconds = 0.0;
};

// Carries the cosmetic verbs the authority's own producers run to every other machine, once each.
// docs/gameplay/responses.md, "Authority and the network".
class NetCosmeticRelay
{
public:
    struct SentTotals
    {
        std::uint64_t Verbs = 0;
        std::uint64_t Refused = 0;
        // Waited kNetCosmeticWaitSeconds for room, or for an entity in it to be published.
        std::uint64_t Expired = 0;
        std::uint64_t Unsendable = 0;
        // Verbs a peer missed for having no room, counted for each peer.
        std::uint64_t Withheld = 0;

        [[nodiscard]] std::uint64_t Lost() const { return Refused + Expired + Unsendable + Withheld; }
    };

    struct ReceivedTotals
    {
        std::uint64_t Run = 0;
        std::uint64_t Late = 0;
        // Named an entity or a tag this machine does not have.
        std::uint64_t Unknown = 0;
        // This machine's own provider, or the verb's contract here, turned it down.
        std::uint64_t Refused = 0;
    };

    struct PublishStats
    {
        std::size_t BytesQueued = 0;
        std::uint32_t Messages = 0;
    };

    // What the dispatcher fills while this machine is an authority with peers.
    [[nodiscard]] CosmeticVerbLog& Log() { return Pending; }

    // Authority, once a frame before the snapshot: one reliable datagram for each peer. What does not fit goes
    // next frame. A peer that joins later hears nothing from before it did.
    PublishStats Publish(NetSession& session, const VerbRegistry& verbs, const NetVerbNames& names,
                         NetSimulationTick now);

    // Client. `now` is the authority's, from the newest snapshot applied. False when the payload is malformed.
    [[nodiscard]] bool Receive(std::span<const std::byte> payload, VerbDispatcher& verbs, const NetVerbNames& names,
                               NetSimulationTick now);

    // Once a frame; logs each end of a run of frames in which verbs were lost.
    void ReportLosses(Logger& log);

    [[nodiscard]] const SentTotals& Sent() const { return SentSums; }
    [[nodiscard]] const ReceivedTotals& Received() const { return ReceivedSums; }
    void Reset() { *this = NetCosmeticRelay{}; }

private:
    // Appends what can go now and takes it out of Pending. Answers how many it appended.
    std::uint32_t Pack(const VerbRegistry& verbs, const NetVerbNames& names, NetSimulationTick now, NetWriter& batch);

    CosmeticVerbLog Pending;
    SentTotals SentSums;
    ReceivedTotals ReceivedSums;
    std::uint64_t LossesReported = 0;
    RepeatedFailureLog Losing{ 120 };
};
