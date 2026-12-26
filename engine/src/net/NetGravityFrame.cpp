#include <net/NetGravityFrame.h>

#include <net/ReplicationCodec.h>
#include <net/ReplicationLayout.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <span>
#include <vector>

namespace
{
// GravityFrame is sent to everyone alike.
constexpr bool kForOwner = false;

// A layout of the one component, so that a frame in a message has the bits and the checks of a replicated one.
const ReplicatedComponent& ReplicatedGravityFrame()
{
    static const ReplicationLayout layout = [] {
        ReplicationLayout made;
        const bool added = made.Add<GravityFrame>();
        assert(added);
        (void)added;
        made.Seal();
        return made;
    }();
    return layout.Components().front();
}

// As the encoding packs: at most a presence bit for each of 64 fields, and no field over its size in memory.
constexpr std::size_t kEncodingRoom = sizeof(std::uint64_t) + sizeof(GravityFrame);

std::size_t MostEncodedBytes() { return (ReplicationMaxComponentBits(ReplicatedGravityFrame()) + 7) / 8; }
} // namespace

bool NetWriteGravityFrame(NetWriter& writer, const GravityFrame& frame)
{
    const ReplicatedComponent& component = ReplicatedGravityFrame();
    // A copy, since ReplicationSnapToWire writes what it rounds back.
    GravityFrame sent = frame;
    const std::span<std::byte> image = std::as_writable_bytes(std::span(&sent, 1));
    if (!ReplicationSnapToWire(component, image))
        return false;
    std::array<std::byte, kEncodingRoom> encoded;
    NetBitWriter bits(encoded);
    if (!ReplicationEncodeComponent(component, image, ReplicationVisibleFields(component, kForOwner), bits))
        return false;
    writer.WriteBytes(bits.Written(), MostEncodedBytes());
    return !writer.Overflowed();
}

std::optional<GravityFrame> NetReadGravityFrame(NetReader& reader)
{
    const ReplicatedComponent& component = ReplicatedGravityFrame();
    std::vector<std::byte> encoded;
    if (!reader.ReadBytes(encoded, MostEncodedBytes()))
        return std::nullopt;
    NetBitReader bits(encoded);
    GravityFrame arrived;
    std::uint64_t carried = 0;
    if (!ReplicationDecodeComponent(component, bits, std::as_writable_bytes(std::span(&arrived, 1)), &carried)
        || carried != ReplicationVisibleFields(component, kForOwner))
        return std::nullopt;
    return arrived;
}
