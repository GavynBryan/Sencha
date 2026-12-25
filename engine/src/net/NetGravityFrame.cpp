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

// The runs' presence bits, then the runs whole.
constexpr std::size_t kMostEncodedBytes = 1 + sizeof(GravityFrame);
} // namespace

bool NetWriteGravityFrame(NetWriter& writer, const GravityFrame& frame)
{
    const ReplicatedComponent& component = ReplicatedGravityFrame();
    GravityFrame sent = frame;
    const std::span<std::byte> image = std::as_writable_bytes(std::span(&sent, 1));
    if (!ReplicationSnapToWire(component, image))
        return false;
    std::array<std::byte, kMostEncodedBytes> encoded;
    NetBitWriter bits(encoded);
    if (!ReplicationEncodeComponent(component, image, ReplicationVisibleFields(component, false), bits))
        return false;
    writer.WriteBytes(bits.Written(), kMostEncodedBytes);
    return !writer.Overflowed();
}

std::optional<GravityFrame> NetReadGravityFrame(NetReader& reader)
{
    const ReplicatedComponent& component = ReplicatedGravityFrame();
    std::vector<std::byte> encoded;
    if (!reader.ReadBytes(encoded, kMostEncodedBytes))
        return std::nullopt;
    NetBitReader bits(encoded);
    GravityFrame arrived;
    std::uint64_t carried = 0;
    if (!ReplicationDecodeComponent(component, bits, std::as_writable_bytes(std::span(&arrived, 1)), &carried)
        || carried != ReplicationVisibleFields(component, false))
        return std::nullopt;
    return arrived;
}
