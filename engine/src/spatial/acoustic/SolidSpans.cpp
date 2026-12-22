#include <spatial/acoustic/SolidSpans.h>

#include <spatial/acoustic/AcousticZone.h>

#include <algorithm>
#include <tuple>

namespace
{
    // Solids this close are one where they are of one surface.
    constexpr float kTouching = 1e-3f;

    // `spans` in order of Enter; the merged ones keep that order.
    void MergeOverlapping(std::vector<SolidSpan>& spans)
    {
        std::size_t kept = 0;
        for (const SolidSpan& span : spans)
        {
            if (kept > 0)
            {
                SolidSpan& last = spans[kept - 1];
                const bool overlaps = span.Enter < last.Leave - kTouching;
                const bool continues = span.Surface == last.Surface && span.Enter <= last.Leave + kTouching;
                if (overlaps || continues)
                {
                    last.Leave = std::max(last.Leave, span.Leave);
                    continue;
                }
            }
            spans[kept++] = span;
        }
        spans.resize(kept);
    }
}

void AppendSolidCrossings(const AcousticZone& zone, std::span<const GameplayTagId> surfaceTags, const Vec3d& from,
                          const Vec3d& to, std::vector<SolidCrossing>& crossings)
{
    std::vector<TriangleBvhCrossing> met;
    zone.Surfaces.AppendCrossings(from, to, met);
    const double length = Vec3d::Distance(from, to);
    for (const TriangleBvhCrossing& crossing : met)
    {
        if (crossing.Triangle >= zone.OwnSurfaceCount)
            continue;
        const std::uint8_t material = zone.SurfaceMaterials[crossing.Triangle];
        crossings.push_back({ .Distance = static_cast<float>(crossing.T * length),
                              .Surface = material < surfaceTags.size() ? surfaceTags[material] : GameplayTagId{},
                              .Entering = !crossing.Backface });
    }
}

std::vector<SolidSpan> PairSolidCrossings(std::vector<SolidCrossing>& crossings)
{
    // At one place a solid is left before the next is entered.
    std::ranges::sort(crossings, {}, [](const SolidCrossing& crossing)
                      { return std::tuple(crossing.Distance, crossing.Entering, crossing.Surface.Value); });

    std::vector<SolidSpan> spans;
    std::vector<SolidCrossing> entered;
    for (const SolidCrossing& crossing : crossings)
    {
        if (crossing.Entering)
        {
            entered.push_back(crossing);
            continue;
        }
        const SolidCrossing& start = entered.empty() ? crossing : entered.back();
        spans.push_back({ start.Distance, crossing.Distance, start.Surface });
        if (!entered.empty())
            entered.pop_back();
    }
    for (const SolidCrossing& unpaired : entered)
        spans.push_back({ unpaired.Distance, unpaired.Distance, unpaired.Surface });

    std::ranges::sort(spans, {}, [](const SolidSpan& span)
                      { return std::tuple(span.Enter, -span.Leave, span.Surface.Value); });
    MergeOverlapping(spans);
    return spans;
}

float SolidLossDecibels(std::span<const SolidSpan> spans, std::span<const SolidLoss> losses)
{
    float decibels = 0.0f;
    for (const SolidSpan& span : spans)
    {
        const auto named = std::ranges::find(losses, span.Surface, &SolidLoss::Surface);
        const SolidLoss loss = named != losses.end() ? *named : SolidLoss{};
        decibels += loss.DecibelsPerSolid + loss.DecibelsPerMetre * (span.Leave - span.Enter);
    }
    return decibels;
}
