#include <zone/RecentLinkExits.h>

#include <core/logging/Logger.h>
#include <ecs/World.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <world/transform/TransformComponents.h>
#include <zone/CrossingAdmission.h>
#include <zone/ResolvedLinks.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>

bool RecentLinkExits::Record(EntityId root, LinkId link, DockSide exit)
{
    Forget(root);
    if (Entries_.size() >= kMaxRecentLinkExits)
    {
        ++Refused_;
        OverloadOpened = Overload.Record() || OverloadOpened;
        return false;
    }
    Entries_.push_back(RecentLinkExit{ .Root = root, .Link = link, .Exit = exit });
    return true;
}

void RecentLinkExits::Forget(EntityId root)
{
    std::erase_if(Entries_, [&](const RecentLinkExit& entry) { return entry.Root == root; });
}

bool RecentLinkExits::CameOutOf(EntityId root, LinkId link, DockSide end) const
{
    return std::ranges::any_of(Entries_, [&](const RecentLinkExit& entry) {
        return entry.Root == root && entry.Link == link && entry.Exit == end;
    });
}

bool RecentLinkExits::AnyCameOutOf(LinkId link, DockSide end) const
{
    return std::ranges::any_of(Entries_,
                               [&](const RecentLinkExit& entry) { return entry.Link == link && entry.Exit == end; });
}

void RecentLinkExits::Prune(const World& world, std::span<const ResolvedLink> active)
{
    std::erase_if(Entries_, [&](const RecentLinkExit& entry) {
        const auto link = std::ranges::find(active, entry.Link, &ResolvedLink::Id);
        const WorldTransform* transform =
            world.IsAlive(entry.Root) ? world.TryGetIfRegistered<WorldTransform>(entry.Root) : nullptr;
        if (link == active.end() || transform == nullptr)
            return true;
        const Vec3d at = transform->Value.Position;
        return !BoxWithinApertureReach(*EndOf(*link, entry.Exit).Frame, Aabb3d(at, at), kStraddlingRootReach);
    });
}

void RecentLinkExits::ReportRefusals(Logger& log)
{
    if (OverloadOpened)
        log.Warn("More than {} entities came out of links at ends that let no traveller in; the rest are drawn uncut "
                 "where they stand across those ends",
                 kMaxRecentLinkExits);
    OverloadOpened = false;
    if (const auto ended = Overload.EndPeriod(); ended.has_value())
        log.Warn("Entities coming out of one-way link ends are within the limit again after {} frames over it, {} "
                 "refused",
                 ended->Periods, ended->Failures);
}

void RecordLinkExit(World& world, EntityId root, const CrossingEnd& entered)
{
    const DockSide exit = OtherSide(entered.Entered);
    if (!entered.Link.IsValid() || LetsTravellerIn(exit, entered.Directions))
    {
        ForgetLinkExit(world, root);
        return;
    }
    (void)world.EnsureResource<RecentLinkExits>().Record(root, entered.Link, exit);
}

void ForgetLinkExit(World& world, EntityId root)
{
    if (RecentLinkExits* exits = world.TryGetResource<RecentLinkExits>())
        exits->Forget(root);
}

bool IsOpenTo(const ResolvedLink& link, DockSide near, EntityId root, LinkEntry entry, const RecentLinkExits* exits)
{
    if (Enters(entry, link, near))
        return true;
    const bool farZoneTakesPart = entry != LinkEntry::Travel || ExitInPhysics(link, near);
    return farZoneTakesPart && exits != nullptr && exits->CameOutOf(root, link.Id, near);
}
