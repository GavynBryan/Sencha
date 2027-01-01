#pragma once

#include <input/InputAction.h>
#include <net/NetSnapshotAck.h>
#include <net/ReplicationCodec.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>

//=============================================================================
// NetPlayerCommand
//
// One player's request, on the wire.
//
// The shape is the usercmd every authoritative shooter has had since Quake: the
// actions a player took and where they were aiming, and nothing about where
// they think they are. The authority simulates from it, so a client that lies
// gets a different lie simulated, not a different position.
//
// It carries actions rather than anything derived from them because deciding
// what an action means is the game's job and the game runs on the authority. A
// client that framed its own movement would be deciding its own speed, and no
// request it never framed -- a jump, a fire, an ability -- could reach the
// authority at all.
//
// Actions ride as a dense array indexed the way the resolved action state is
// indexed. Both ends run the same build against the same content, so the
// vocabulary matches for the same reason the component tables do; a mismatch
// scrambles that client's own controls and reaches nothing else, because the
// authority validates every effect an action can have.
//
// The channel is unreliable, so a command carries the last few ticks rather
// than one. A dropped datagram then costs nothing as long as the next arrives,
// which is far cheaper than making input reliable and paying a retransmit
// stall on the one thing that cannot wait.
//=============================================================================

// Decode-boundary caps. Sized from what the format allows, never from anything
// a peer said, and small enough that the worst case a peer can force still fits
// one datagram.
inline constexpr std::size_t kNetMaxCommandActions = 32;
inline constexpr std::size_t kNetMaxCommandRecords = 8;

// One tick of resolved actions, and the aim they were taken with.
//
// Aim rides per tick because movement is derived from it: the direction a
// player asks for is their input framed by where they are looking, so a tick
// simulated against a different aim walks a different path. Sending one sample
// per datagram and applying it to every tick in the window made the two
// machines answer different questions -- against a wall or a corner, that is
// the difference between stopping and not.
struct NetCommandRecord
{
    std::uint64_t Tick = 0;
    // The pawn's relocation serial whose frame the aim is in: one the authority
    // has already reached, which carries the aim through any relocation since.
    std::uint32_t Serial = 0;
    float Yaw = 0.0f;
    float Pitch = 0.0f;
    std::uint8_t ActionCount = 0;
    std::array<InputActionValue, kNetMaxCommandActions> Actions{};
    // The tick's action transitions in order; every edge names an action below
    // ActionCount.
    InputActionEdgeList Edges;

    [[nodiscard]] std::span<const InputActionValue> Values() const
    {
        return std::span(Actions).subspan(0, ActionCount);
    }
};

struct NetPlayerCommand
{
    // Which snapshots this client has applied. It travels back with the input
    // because the input already travels every tick, and because the authority
    // cannot compute a correct difference without it: a snapshot that was
    // written is not a snapshot that arrived, and a delta measured from one the
    // client never received describes a state it was never in.
    //
    // Evidence, not a high-water mark -- see NetSnapshotAck. A mark alone would
    // vouch for the snapshots lost behind it.
    NetSnapshotAck SnapshotAck;

    std::uint8_t RecordCount = 0;
    // Newest first. The rest are the redundancy window: ticks the authority may
    // already have, resent so that losing one datagram loses no input.
    std::array<NetCommandRecord, kNetMaxCommandRecords> Records{};

    [[nodiscard]] std::span<const NetCommandRecord> Ticks() const
    {
        return std::span(Records).subspan(0, RecordCount);
    }
};

// Writes as many records as fit, newest first, and reports how many went. A
// command that cannot fit even its newest record writes nothing and returns
// zero: dropping the oldest redundancy is a graceful loss, and truncating a
// record would be a corrupt one.
std::size_t NetEncodePlayerCommand(const NetPlayerCommand& command,
                                   NetBitWriter& writer);

// The same message carrying an acknowledgement and no input.
//
// A client with nothing to say still has something to confirm, and until this
// existed it could not: the command message was the only thing carrying a
// snapshot acknowledgement, and it refused to encode without a record. So a
// client that had not been given a pawn yet -- which is exactly the join
// window, and every spectator for as long as it spectates -- never advanced a
// floor, and the authority went on sending it whole entities at roughly twice
// a delta's cost, during the one stretch where it has the least room for them.
[[nodiscard]] bool NetEncodeCommandAck(const NetSnapshotAck& ack,
                                       NetBitWriter& writer);

// Every field a peer controls is bounded here: counts against the caps above,
// and floats rejected unless finite. A caller that gets false has a malformed
// message and nothing half-applied.
[[nodiscard]] bool NetDecodePlayerCommand(NetBitReader& reader,
                                          NetPlayerCommand& out);

//=============================================================================
// NetPeerCommandBuffer
//
// One peer's commands, held until the ticks they name.
//
// A command's tick is the authority tick it runs on, and nothing else: the
// authority takes the record that names the tick it is running, so everything
// up to that tick is answered (docs/plans/networking.md, section 7.3).
//
// A record that has not arrived leaves its tick to be filled in. What was held
// goes on being held, since a player holding forward through a lost datagram
// still is, and nothing is pressed. When the record does come it is not run,
// but a tap in it was asked for once and never seen, so its edges join the next
// tick.
//=============================================================================
class NetPeerCommandBuffer
{
public:
    // How far ahead of the authority a record may be and still be kept, which
    // bounds what a peer can make the authority hold.
    static constexpr std::size_t kCapacity = 32;

    // The ticks LeastLead looks back over: a second at sixty.
    static constexpr std::size_t kLeadWindow = 60;

    void Receive(const NetPlayerCommand& command);

    // What the peer's pawn is simulated with on `tick`. False until a record
    // has arrived: a peer that has not spoken has no input, not zeroed input.
    [[nodiscard]] bool Take(std::uint64_t tick, NetCommandRecord& out);

    // What this peer has proved it holds, merged across every command that has
    // arrived. Only ever gains: a datagram that overtakes a newer one carries
    // an older view, which can add to what is known and never subtract.
    [[nodiscard]] const NetSnapshotAck& SnapshotAck() const { return AckedSnapshot; }

    // The last tick taken. Every record up to it is answered, whether it was
    // run or its tick was filled in.
    [[nodiscard]] std::uint64_t RanThrough() const { return Ran; }

    // How many ticks early the newest record was, at the worst tick of the last
    // kLeadWindow. Below zero that tick was filled in. The client steers its
    // clock by this, so it is what jitter, loss and a slow frame rate at either
    // end come to, measured rather than guessed. Nothing before the peer speaks.
    [[nodiscard]] std::optional<std::int64_t> LeastLead() const;

    [[nodiscard]] std::uint64_t FilledTicks() const { return Filled; }
    [[nodiscard]] std::uint64_t LateRecords() const { return Late; }

private:
    void Keep(const NetCommandRecord& record);
    void KeepEdgesOfLate(const NetCommandRecord& record);
    void NoteTaken(std::uint64_t tick, bool filled);

    // By tick modulo the capacity; a record whose tick is not the one asked
    // for is a leftover.
    std::array<std::optional<NetCommandRecord>, kCapacity> Records{};
    // The newest record there is up to the last tick taken: what is held.
    std::optional<NetCommandRecord> Held;
    // Edges of records that came after their tick, for the next one.
    std::optional<NetCommandRecord> LateEdges;

    std::uint64_t Ran = 0;
    bool HasRun = false;
    // Bit n: the tick n before Ran was filled in, and its record has not come.
    std::uint32_t Awaited = 0;

    std::uint64_t Newest = 0;
    std::array<std::int64_t, kLeadWindow> Leads{};
    std::size_t LeadCount = 0; // since the peer was last within reach

    NetSnapshotAck AckedSnapshot;
    std::uint64_t Filled = 0;
    std::uint64_t Late = 0;
};
