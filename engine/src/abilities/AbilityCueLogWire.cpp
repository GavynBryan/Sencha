#include <abilities/AbilityCueLogWire.h>

#include <gameplay_tags/GameplayTagWire.h>

#include <algorithm>
#include <span>

namespace
{
AbilityCueWireEntry EntryToWire(const ReplicationWireContext& context, const AbilityCueEntry& entry)
{
    AbilityCueWireEntry out;
    if (entry.Seq == 0)
        return out;
    out.Ticks.Values[0] = entry.Activation;
    out.Ticks.Values[1] = entry.Tick;
    // One without a name when the cue was made may be named in the snapshot that tells of it.
    out.Ticks.Values[2] = entry.TargetName != 0 ? entry.TargetName : context.WireEntity(entry.Target);
    out.Words.Values[0] = static_cast<std::uint32_t>(entry.Seq) | static_cast<std::uint32_t>(entry.Op) << 16;
    out.Words.Values[1] = WireTag(context, entry.Cue);
    out.Words.Values[2] = entry.Ordinal;
    out.Point = entry.Point;
    out.Normal = entry.Normal;
    out.GravityFrame = entry.GravityFrame;
    return out;
}

AbilityCueEntry EntryFromWire(const ReplicationWireContext& context, const AbilityCueWireEntry& in)
{
    AbilityCueEntry entry;
    entry.Seq = static_cast<std::uint16_t>(in.Words.Values[0]);
    if (entry.Seq == 0)
        return entry;
    entry.Op = static_cast<std::uint16_t>(in.Words.Values[0] >> 16);
    entry.Cue = LocalTag(context, in.Words.Values[1]);
    entry.Ordinal = static_cast<std::uint8_t>(std::min(in.Words.Values[2], 0xFFu));
    entry.Activation = in.Ticks.Values[0];
    entry.Tick = in.Ticks.Values[1];
    entry.TargetName = in.Ticks.Values[2];
    entry.Target = context.LocalEntity(entry.TargetName);
    entry.Point = in.Point;
    entry.Normal = in.Normal;
    entry.GravityFrame = in.GravityFrame;
    return entry;
}
} // namespace

void ReplicationCodec<AbilityCueLog>::ToWire(const ReplicationWireContext& context, const AbilityCueLog& log,
                                             ReplicationImage& image)
{
    std::ranges::transform(log.Entries, image.Resize<AbilityCueWireEntry>(0, kAbilityCueLogCapacity).begin(),
                           [&](const AbilityCueEntry& entry) { return EntryToWire(context, entry); });
    AbilityCueWireCounters& counters = image.HeadAs<AbilityCueLogWire>().Counters;
    counters.Values[0] = log.NextSeq;
    counters.Values[1] = log.Overwritten;
}

void ReplicationCodec<AbilityCueLog>::FromWire(const ReplicationWireContext& context, const ReplicationImage& image,
                                               AbilityCueLog& log)
{
    // A cue is shown as it arrives, so a target that arrives after it is not waited for.
    ReplicationWireContext now = context;
    now.Unresolved = nullptr;
    // A peer may send a list of any length up to its most. The rest of the ring is empty then.
    const std::span<const AbilityCueWireEntry> sent = image.List<AbilityCueWireEntry>(0);
    for (std::size_t i = 0; i < kAbilityCueLogCapacity; ++i)
        log.Entries[i] = i < sent.size() ? EntryFromWire(now, sent[i]) : AbilityCueEntry{};
    const AbilityCueWireCounters& counters = image.HeadAs<AbilityCueLogWire>().Counters;
    log.NextSeq = static_cast<std::uint16_t>(counters.Values[0]);
    log.Overwritten = counters.Values[1];
}
