#include <zone/WorldLinkValidation.h>

#include <zone/ApertureClaims.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <string>
#include <utility>

namespace
{

bool Contains(std::span<const ZoneId> zones, ZoneId zone)
{
    return std::find(zones.begin(), zones.end(), zone) != zones.end();
}

// Volumes that share more than a face: zones that only touch are not overlapping.
bool BoundsOverlap(const Aabb3d& a, const Aabb3d& b)
{
    return a.Min.X < b.Max.X && b.Min.X < a.Max.X && a.Min.Y < b.Max.Y && b.Min.Y < a.Max.Y && a.Min.Z < b.Max.Z
        && b.Min.Z < a.Max.Z;
}

bool DockJoins(std::span<const AuthoredDockCookInput> docks, ZoneId a, ZoneId b)
{
    return std::any_of(docks.begin(), docks.end(), [&](const AuthoredDockCookInput& input) {
        return (input.Dock.ZoneA == a && input.Dock.ZoneB == b) || (input.Dock.ZoneA == b && input.Dock.ZoneB == a);
    });
}

using LinkReport = std::function<void(ContentRiskSeverity, LinkId, std::string rule, std::string message)>;

struct LinkSide
{
    DockSide Side;
    const char* Name;
    const PersistableRef& Ref;
    ZoneId Zone;
};

// The minimum rise of a link whose two apertures are valid.
void JudgeExitRise(const WorldLink& link, std::span<const LinkSide, 2> sides,
                   std::span<const AuthoredApertureCookInput* const, 2> apertures, float characterHeight,
                   const LinkReport& report)
{
    const float rise = link.MinimumExitRise;
    if (!std::isfinite(rise) || rise < 0.0f)
    {
        report(ContentRiskSeverity::Error, link.Id, std::string(LinkRule::ExitRiseInvalid),
               std::format("link {} has a minimum rise of {}; it is 0 metres or more", LinkIdToString(link.Id), rise));
        return;
    }
    for (std::size_t index = 0; index < sides.size(); ++index)
    {
        const ApertureFrame exit =
            MakeApertureFrame(apertures[index]->Transform, apertures[index]->Aperture.HalfExtents);
        if (LetsTravellerOut(sides[index].Side, link.Directions) && !SlowArrivalClearsRim(exit, rise, characterHeight))
            report(ContentRiskSeverity::Warning, link.Id, std::string(LinkRule::ExitRiseTooLow),
                   std::format("link {} end {} lies in a floor, and a minimum rise of {} m does not bring a character "
                               "coming out of it slowly up to the edge: it may sink back in",
                               LinkIdToString(link.Id), sides[index].Name, rise));
    }
}

} // namespace

bool SlowArrivalClearsRim(const ApertureFrame& exit, float minimumExitRise, float characterHeight)
{
    return !ApertureFacesUp(exit, Vec3d::Up()) || minimumExitRise >= characterHeight * 0.5f;
}

std::vector<ContentRiskRecord> ValidateAuthoredLinks(const WorldPartitionManifest& manifest,
                                                     std::span<const AuthoredDockCookInput> docks,
                                                     std::span<const AuthoredLinkCookInput> links,
                                                     std::span<const AuthoredApertureCookInput> apertures,
                                                     std::span<const ZoneId> collectedZones,
                                                     float characterHeight)
{
    std::vector<const WorldLink*> sorted;
    sorted.reserve(links.size());
    for (const AuthoredLinkCookInput& input : links)
        sorted.push_back(&input.Link);
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const WorldLink* a, const WorldLink* b) { return a->Id.Value < b->Id.Value; });

    ApertureClaims claims;
    for (const WorldLink* link : sorted)
        claims.Add(*link);

    std::vector<ContentRiskRecord> records;
    const LinkReport report = [&](ContentRiskSeverity severity, LinkId link, std::string rule, std::string message) {
        records.push_back({ .Severity = severity,
                            .Kind = ContentRiskSourceKind::Link,
                            .SourceId = link.Value,
                            .RuleId = std::move(rule),
                            .Message = std::move(message) });
    };

    for (const WorldLink* link : sorted)
    {
        const std::string name = LinkIdToString(link->Id);
        const bool hasA = link->EndpointA.Target.IsValid();
        const bool hasB = link->EndpointB.Target.IsValid();
        if (!hasA && !hasB)
            continue;
        if (hasA != hasB)
        {
            report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::EndpointOne),
                   std::format("link {} names one aperture; a link names two or none", name));
            continue;
        }
        if (link->EndpointA.Target == link->EndpointB.Target)
            report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::EndpointSame),
                   std::format("link {} names aperture {} at both ends", name,
                               PersistentEntityIdToString(link->EndpointA.Target)));

        const LinkSide sides[] = { { DockSide::A, "A", link->EndpointA, link->ZoneA },
                                   { DockSide::B, "B", link->EndpointB, link->ZoneB } };
        const AuthoredApertureCookInput* found[2] = { nullptr, nullptr };
        bool framesValid = true;
        for (int index = 0; index < 2; ++index)
        {
            const LinkSide& side = sides[index];
            const std::string target = PersistentEntityIdToString(side.Ref.Target);
            const AuthoredApertureCookInput* aperture = FindAuthoredAperture(apertures, side.Ref.Target);
            found[index] = aperture;
            if (aperture == nullptr)
            {
                framesValid = false;
                if (Contains(collectedZones, side.Zone))
                    report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::EndpointNotAperture),
                           std::format("link {} end {} names {}, which is no aperture in the loaded zones", name,
                                       side.Name, target));
                continue;
            }
            if (aperture->Zone != side.Zone)
                report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::ZoneMismatch),
                       std::format("link {} end {} says zone {}, but aperture {} is in zone {}", name, side.Name,
                                   ZoneDisplayName(manifest, side.Zone), target,
                                   ZoneDisplayName(manifest, aperture->Zone)));
            const ApertureFrameFault fault = CheckApertureFrame(aperture->Transform, aperture->Aperture.HalfExtents);
            if (fault != ApertureFrameFault::None)
            {
                framesValid = false;
                report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::ApertureInvalid),
                       std::format("link {} end {}: aperture {} has a {}", name, side.Name, target,
                                   ApertureFrameFaultName(fault)));
            }
            for (const LinkId other : claims.Claimants(side.Ref.Target))
                if (other != link->Id)
                    report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::ApertureClaimedTwice),
                           std::format("link {} end {}: aperture {} is also named by link {}", name, side.Name,
                                       target, LinkIdToString(other)));
        }

        if (framesValid)
        {
            const Vec2d halfA = found[0]->Aperture.HalfExtents;
            const Vec2d halfB = found[1]->Aperture.HalfExtents;
            if (!ApertureExtentsMatch(halfA, halfB))
                report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::ExtentsDiffer),
                       std::format("link {} joins apertures of {}x{} and {}x{} half extents", name, halfA.X, halfA.Y,
                                   halfB.X, halfB.Y));
            JudgeExitRise(*link, sides, found, characterHeight, report);
        }

        const ZoneHeader* zoneA = FindZoneHeader(manifest, link->ZoneA);
        const ZoneHeader* zoneB = FindZoneHeader(manifest, link->ZoneB);
        if (zoneA != nullptr && zoneB != nullptr && zoneA != zoneB && zoneA->Bounds.IsValid() && zoneB->Bounds.IsValid()
            && BoundsOverlap(zoneA->Bounds, zoneB->Bounds) && !DockJoins(docks, link->ZoneA, link->ZoneB))
            report(ContentRiskSeverity::Error, link->Id, std::string(LinkRule::ZonesOverlap),
                   std::format("link {} joins zones {} and {}, whose bounds overlap with no dock between them", name,
                               ZoneDisplayName(manifest, link->ZoneA), ZoneDisplayName(manifest, link->ZoneB)));
    }

    std::stable_sort(records.begin(), records.end(), [](const ContentRiskRecord& a, const ContentRiskRecord& b) {
        if (a.SourceId != b.SourceId)
            return a.SourceId < b.SourceId;
        return a.RuleId < b.RuleId;
    });

    std::vector<const AuthoredApertureCookInput*> unlinked;
    for (const AuthoredApertureCookInput& aperture : apertures)
        if (claims.Claimants(aperture.Id).empty())
            unlinked.push_back(&aperture);
    std::sort(unlinked.begin(), unlinked.end(),
              [](const auto* a, const auto* b) { return a->Id.Value < b->Id.Value; });
    for (const AuthoredApertureCookInput* aperture : unlinked)
        records.push_back({ .Severity = ContentRiskSeverity::Warning,
                            .Kind = ContentRiskSourceKind::Entity,
                            .SourceId = aperture->Id.Value,
                            .RuleId = std::string(LinkRule::ApertureUnlinked),
                            .Message = std::format("aperture {} in zone {} is named by no link",
                                                   PersistentEntityIdToString(aperture->Id),
                                                   ZoneDisplayName(manifest, aperture->Zone)) });
    return records;
}
