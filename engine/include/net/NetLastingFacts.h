#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <net/NetAuthoredValue.h>
#include <net/NetChannel.h>
#include <net/NetSession.h>
#include <zone/ZoneId.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

class Logger;

// What is so on the authority until it changes, and that every other machine is to know: a peer is told the
// newest of each fact, whenever it joined, and told when one is over. docs/architecture/lasting-facts.md.

// Whose facts one is among. Each kind's number is given by whoever names and reads it, and is wire format.
enum class NetFactKind : std::uint8_t
{
};

struct NetFactKey
{
    NetFactKind Kind{};
    std::uint64_t Id = 0;

    friend auto operator<=>(const NetFactKey&, const NetFactKey&) = default;
};

// The zone an entity of the authority is in; an invalid one for an entity that belongs to none.
using NetZoneOfEntity = std::function<ZoneId(EntityId)>;

// The entry's first byte, its kind and its id.
inline constexpr std::size_t kNetFactKeyBytes = 10;
inline constexpr std::size_t kNetFactLengthBytes = 2;
// In a message of its own, it takes all of the window that facts may.
inline constexpr std::size_t kNetMaxFactBytes = kNetFactReliableShare * kNetMaxFragmentPayloadBytes
                                              - kNetPayloadKindBytes - kNetFactKeyBytes - kNetFactLengthBytes;
// One that changes more often than this is told as it is then.
inline constexpr double kNetFactRestSeconds = 0.1;

// The authority's half. Each pass names every fact there is; one that goes unnamed is over.
class NetFactPublisher
{
public:
    struct PublishStats
    {
        std::size_t BytesQueued = 0;
        std::uint32_t Messages = 0;
    };

    // `now` in seconds.
    void BeginPass(double now);
    // Whether `key` needs no Set in this pass: it is known as `version`, or was set too recently. An invalid zone
    // is where every peer is.
    [[nodiscard]] bool Keep(const NetFactKey& key, ZoneId zone, std::uint64_t version);
    // It cannot be put in words yet: peers keep what they were told of it last.
    void Wait(const NetFactKey& key) { (void)Name(key); }
    // `leftOut` parts of it are too long for a peer to be told, which `bytes` say and is counted.
    void Set(const NetFactKey& key, ZoneId zone, std::uint64_t version, std::span<const std::byte> bytes,
             std::uint32_t leftOut = 0);
    // No peer can be told this version of it, which is counted.
    void Refuse(const NetFactKey& key, ZoneId zone, std::uint64_t version);
    // Whichever of the three `wrote` comes to.
    void Put(const NetFactKey& key, ZoneId zone, std::uint64_t version, NetEncodeResult wrote,
             std::span<const std::byte> bytes, std::uint32_t leftOut = 0);
    void EndPass();

    // To each peer what it has not been told, longest unchanged first, while its reliable window has room. What
    // does not go now goes in a later frame, as it is then.
    PublishStats Publish(NetSession& session, const std::function<bool(PeerId, ZoneId)>& holdsZone);

    // Logs when there begins to be a fact, or a part of one, that no peer can be told, and when there is none left.
    void ReportUntold(Logger& log);

    [[nodiscard]] std::size_t Count() const { return Facts.size(); }
    [[nodiscard]] std::size_t RefusedNow() const;
    [[nodiscard]] std::size_t LeftOutNow() const;
    void Reset() { *this = NetFactPublisher{}; }

private:
    struct Fact
    {
        NetFactKey Key;
        ZoneId Zone{};
        std::uint64_t Version = 0;
        // Counts up over every fact set.
        std::uint64_t Order = 0;
        double SetAt = 0.0;
        bool Named = false;
        bool Refused = false;
        std::uint32_t LeftOut = 0;
        std::vector<std::byte> Bytes{};
    };

    struct Told
    {
        NetFactKey Key;
        std::uint64_t Order = 0;
    };

    struct Peer
    {
        PeerId Id;
        // By key.
        std::vector<Told> Knows{};
    };

    // By key; null when it is new.
    [[nodiscard]] Fact* Name(const NetFactKey& key);
    [[nodiscard]] const Fact* Find(const NetFactKey& key) const;
    [[nodiscard]] Peer& PeerOf(PeerId id);
    void CollectDue(const Peer& peer, const std::function<bool(PeerId, ZoneId)>& holdsZone);
    // One message from Over and Due, which are not both empty, taking what it holds off them.
    [[nodiscard]] std::span<const std::byte> Pack(Peer& peer);

    // By key.
    std::vector<Fact> Facts;
    std::vector<Peer> Peers;
    std::uint64_t LastOrder = 0;
    double Now = 0.0;
    RepeatedFailureLog Refusing{ 120 };
    RepeatedFailureLog LeavingOut{ 120 };

    // Of the peer being told: what is over, and what to tell, each last first.
    std::vector<NetFactKey> Over;
    std::vector<const Fact*> Due;
    std::vector<std::byte> Message;
};

// Every other machine's half: what it was told last of each fact.
class NetFactStore
{
public:
    struct Fact
    {
        NetFactKey Key;
        // Counts up over every fact received, so one that was told again has a new one.
        std::uint64_t Version = 0;
        std::vector<std::byte> Bytes;
    };

    // False when the payload is malformed.
    [[nodiscard]] bool Receive(std::span<const std::byte> payload);
    // In order of their ids.
    [[nodiscard]] std::span<const Fact> Of(NetFactKind kind) const;
    [[nodiscard]] std::size_t Count() const { return Facts.size(); }
    void Clear() { Facts.clear(); }

private:
    // By key.
    std::vector<Fact> Facts;
    std::uint64_t LastVersion = 0;
};
