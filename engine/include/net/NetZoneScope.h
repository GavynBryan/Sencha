#pragma once

#include <net/NetChannel.h>
#include <zone/ZoneAccount.h>
#include <zone/ZoneId.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

//=============================================================================
// Zone scope: which zones a peer holds, and which it has proved it holds
//
// A session that streams a world cannot send a peer state for a room it has
// not loaded. There is nowhere to put it: the entities are in a storage
// partition that does not exist on that machine yet, and an applier that
// creates them anyway builds a second copy of a room the client is about to
// load properly.
//
// So residency is negotiated rather than assumed, in three messages:
//
//   Grant   authority -> peer   "hold this zone", with the zone's account
//   Ack     peer -> authority   "I have it, attached and finalized"
//   Revoke  authority -> peer   "you can let it go"
//
// The invariant that makes it worth the round trip: the authority never sends
// entity state for a zone the peer has not acked. A grant is not permission to
// receive, it is an instruction to load; the ack is what opens the zone.
//
// All three ride the reliable ordered channel. None of them has a next one that
// supersedes it -- a lost grant is a room the client never loads, a lost revoke
// is one it holds forever, a lost ack is a room the authority never fills --
// and the order matters as much as the delivery, because grant, revoke, grant
// arriving in any other order describes a different world.
//=============================================================================

enum class NetZoneScopeVerb : std::uint8_t
{
    Grant = 1,
    Revoke = 2,
    // A held zone's account changed: its absent ids as they now are, and the
    // members another zone authored that arrived since the peer was told.
    Account = 3,
};

struct NetZoneScopeUpdate
{
    ZoneId Zone;
    NetZoneScopeVerb Verb = NetZoneScopeVerb::Grant;
    // A grant carries the authority's account of the zone, which the peer's
    // import of it follows, and an account verb what was added to it; a revoke
    // carries none.
    ZoneAccount Account;
};

// What a grant or account verb is fitted to: a quarter of the reliable window, so
// one never waits for the whole window to drain and the window keeps room for
// the reliable traffic it shares. docs/zone/membership.md, "Client sync".
inline constexpr std::size_t kNetZoneAccountBudgetBytes = kNetMaxReliableMessageBytes / 4;

// What fitting an update left out. Absent ids are kept first, then members in
// the order the account holds them.
struct NetZoneAccountLeftOut
{
    std::size_t Absent = 0;
    std::size_t Moved = 0;
};

// The bytes an update encodes to, its payload-kind byte included.
[[nodiscard]] std::size_t NetZoneScopeUpdateBytes(const NetZoneScopeUpdate& update);

// Whether a member can travel at all: alone in an account verb with nothing
// else, within one reliable message. One that cannot is refused, never owed.
[[nodiscard]] bool NetZoneAccountMemberFits(std::span<const std::byte> payload);

// Trims an update's account until it encodes within `budget` bytes: members
// from the back, then absent ids. A lone first member larger than the budget is
// kept while the update still fits one reliable message, so it goes in a
// message of its own.
NetZoneAccountLeftOut NetFitZoneAccount(NetZoneScopeUpdate& update, std::size_t budget);

// One kind carrying a verb rather than two kinds. They are the same fact about
// the same zone read in two directions, and one decoder is one place for a
// client to be wrong about zone scope instead of two.
//
// Encodes into `out`, writing the payload-kind byte itself. Returns the bytes
// used, or zero if it would not fit.
[[nodiscard]] std::size_t NetEncodeZoneScopeUpdate(const NetZoneScopeUpdate& update,
                                                   std::span<std::byte> out);
[[nodiscard]] bool NetDecodeZoneScopeUpdate(std::span<const std::byte> bytes,
                                            NetZoneScopeUpdate& out);

// The peer's half. Carries only the zone: which peer said it is the session's
// to know, and a message that named its own sender would be a message a peer
// could lie in.
[[nodiscard]] std::size_t NetEncodeZoneAck(ZoneId zone, std::span<std::byte> out);
[[nodiscard]] bool NetDecodeZoneAck(std::span<const std::byte> bytes, ZoneId& out);

enum class NetZoneScopeState : std::uint8_t
{
    // Not this peer's to hold. Also what a revoked zone becomes: there is no
    // difference between a room a peer never had and one it has let go.
    None = 0,
    // Told to load it. Nothing may be sent about it yet.
    Granted,
    // It said it has it. State for the zone flows from here.
    Acked,
};

// One peer's zone scope. Held per peer beside everything else that peer has
// been told, because that is exactly what this is.
class NetZoneScope
{
public:
    struct Entry
    {
        ZoneId Zone;
        NetZoneScopeState State = NetZoneScopeState::None;
        // Authority side: what this peer has been told of the zone's account.
        ZoneAccountIds Accounted;
    };

    // Authority side. Each returns whether the call changed anything, which is
    // also whether there is a message to send: re-granting a zone the peer is
    // already loading is not news, and sending it again would be an instruction
    // to load a room it is in the middle of loading.
    bool Grant(ZoneId zone);
    bool Revoke(ZoneId zone);

    // The peer confirmed it holds the zone. False for a zone it was never
    // granted -- which is a peer claiming a room nobody offered it, and a
    // protocol violation rather than something to absorb quietly.
    //
    // Acking twice is not that. The reliable channel does not deliver a message
    // twice, but a client that acks on every attach would, and answering an
    // honest peer with a strike is worse than answering it with nothing.
    bool Acknowledge(ZoneId zone);

    [[nodiscard]] NetZoneScopeState StateOf(ZoneId zone) const;

    // Authority side: what this peer has been told of a held zone's account;
    // null for a zone it does not hold.
    [[nodiscard]] const ZoneAccountIds* AccountedOf(ZoneId zone) const;
    void SetAccounted(ZoneId zone, ZoneAccountIds told);

    // Authority side: the same for what no grant gates, which every peer holds
    // with the session: the persistent partition (as kWorldSceneZone) and any
    // resident zone outside scope control. Null for one not yet told.
    [[nodiscard]] const ZoneAccountIds* UnscopedAccountedOf(ZoneId zone) const;
    void SetUnscopedAccounted(ZoneId zone, ZoneAccountIds told);
    // Forgets every ungated zone not in `zones`, its confirmation included.
    void RetainUnscoped(std::span<const ZoneId> zones);

    // Authority side: the peer said it holds a zone outside scope control, so
    // that zone's entities may be sent to it. Never revoked by the authority; an
    // ungated zone it stops holding forgets it (RetainUnscoped).
    void ConfirmUngated(ZoneId zone);
    [[nodiscard]] bool HasConfirmedUngated(ZoneId zone) const;

    // The flow-control question, and the only one the snapshot writer asks.
    //
    // An invalid zone is the persistent partition, which every peer has by
    // definition and which no grant gates: a session's own spawned entities
    // live there, and gating them would mean a player could not be told about
    // the pawn they are driving.
    [[nodiscard]] bool CanReceive(ZoneId zone) const;

    // Whether the peer may be told of what is in `zone`, where `streamed` are the zones under scope control,
    // ascending: such a one it was granted and has acked, and any other it has confirmed.
    [[nodiscard]] bool MayBeToldOf(ZoneId zone, std::span<const ZoneId> streamed) const;

    // Ascending by zone id, so a diagnostic reads the same twice.
    [[nodiscard]] std::span<const Entry> Entries() const { return Zones_; }
    [[nodiscard]] std::size_t Size() const { return Zones_.size(); }

    void Clear()
    {
        Zones_.clear();
        Unscoped_.clear();
        Confirmed_.clear();
    }

private:
    [[nodiscard]] Entry* Find(ZoneId zone);
    [[nodiscard]] const Entry* Find(ZoneId zone) const;

    // Sorted by zone id. A handful of entries per peer -- the resident set is
    // bounded by the streaming cap -- so this is a scan over a cache line or
    // two rather than a hash probe, and it makes the order a contract.
    std::vector<Entry> Zones_;
    // Unordered and few: one per ungated zone.
    std::vector<Entry> Unscoped_;
    // Ascending: ungated zones the peer said it holds. The writer asks once per entity.
    std::vector<ZoneId> Confirmed_;
};
