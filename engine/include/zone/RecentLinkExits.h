#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <ecs/EntityId.h>
#include <zone/WorldPartitionIds.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Logger;
class World;
enum class LinkEntry : std::uint8_t;
struct CrossingEnd;
struct ResolvedLink;

// Roots recorded at once. Past it a root coming out of a one-way end is not
// recorded, and is drawn uncut there: docs/zone/links.md, "Recent exits".
inline constexpr std::size_t kMaxRecentLinkExits = 256;

struct RecentLinkExit
{
    EntityId Root{};
    LinkId Link{};
    DockSide Exit = DockSide::A;
};

// A World resource: each root that came out of a link at an end letting no
// traveller in, while it stays within kStraddlingRootReach of that end. Not saved.
class RecentLinkExits
{
public:
    // Replaces `root`'s record. All or nothing: past kMaxRecentLinkExits it
    // records none and counts a refusal.
    bool Record(EntityId root, LinkId link, DockSide exit);
    void Forget(EntityId root);

    [[nodiscard]] bool CameOutOf(EntityId root, LinkId link, DockSide end) const;
    [[nodiscard]] bool AnyCameOutOf(LinkId link, DockSide end) const;

    // Drops what died, what names a link no longer active, and what stands
    // farther than kStraddlingRootReach from the end it came out of.
    void Prune(const World& world, std::span<const ResolvedLink> active);

    // Once a frame; logs each end of a run of frames with refusals.
    void ReportRefusals(Logger& log);

    [[nodiscard]] std::span<const RecentLinkExit> Entries() const { return Entries_; }
    [[nodiscard]] std::uint64_t Refused() const { return Refused_; }

private:
    std::vector<RecentLinkExit> Entries_;
    std::uint64_t Refused_ = 0;
    RepeatedFailureLog Overload;
    bool OverloadOpened = false;
};

// After `root` crossed `entered`: records the end it came out of when the link
// lets no traveller in there, else forgets any exit recorded before.
void RecordLinkExit(World& world, EntityId root, const CrossingEnd& entered);
void ForgetLinkExit(World& world, EntityId root);

// Whether what belongs to `root` (an eye, a body part, a shot) reaches through the end `near` of `link`: it lets
// everyone's in, as Enters says, or `root` came out of it. For LinkEntry::Travel the far zone is in Physics either way.
[[nodiscard]] bool IsOpenTo(const ResolvedLink& link, DockSide near, EntityId root, LinkEntry entry,
                            const RecentLinkExits* exits);
