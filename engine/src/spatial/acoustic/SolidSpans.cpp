#include <spatial/acoustic/SolidSpans.h>

#include <spatial/acoustic/AcousticZone.h>

#include <algorithm>
#include <iterator>
#include <tuple>

namespace
{
    // Metres within which two surfaces are at one place. Solids that touch are one where they are of
    // one surface, and rounding can put a solid's near face before the far face of the one it touches.
    constexpr float kTouching = 1e-3f;

    // Which of the solids entered is left at `distance`: the last entered before this place, or a solid
    // too thin to have two places.
    std::vector<SolidCrossing>::iterator SolidLeftAt(float distance, std::vector<SolidCrossing>& entered)
    {
        const auto before = std::find_if(entered.rbegin(), entered.rend(), [&](const SolidCrossing& crossing)
                                         { return crossing.Distance < distance - kTouching; });
        return before != entered.rend() ? std::prev(before.base()) : std::prev(entered.end());
    }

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
                          const Vec3d& to, SolidLine& line)
{
    line.OfOneZone.clear();
    zone.Surfaces.AppendCrossings(from, to, line.OfOneZone);
    const double length = Vec3d::Distance(from, to);
    for (const TriangleBvhCrossing& crossing : line.OfOneZone)
    {
        if (crossing.Triangle >= zone.OwnSurfaceCount)
            continue;
        const std::uint8_t material = zone.SurfaceMaterials[crossing.Triangle];
        line.Crossings.push_back({ .Distance = static_cast<float>(crossing.T * length),
                                   .Surface = material < surfaceTags.size() ? surfaceTags[material] : GameplayTagId{},
                                   .Entering = !crossing.Backface });
    }
}

void PairSolidCrossings(SolidLine& line)
{
    std::ranges::sort(line.Crossings, {}, [](const SolidCrossing& crossing)
                      { return std::tuple(crossing.Distance, crossing.Entering, crossing.Surface.Value); });

    std::vector<SolidSpan>& spans = line.Spans;
    std::vector<SolidCrossing>& entered = line.Entered;
    spans.clear();
    entered.clear();
    for (const SolidCrossing& crossing : line.Crossings)
    {
        if (crossing.Entering)
        {
            entered.push_back(crossing);
            continue;
        }
        if (entered.empty())
        {
            spans.push_back({ crossing.Distance, crossing.Distance, crossing.Surface });
            continue;
        }
        const auto start = SolidLeftAt(crossing.Distance, entered);
        spans.push_back({ start->Distance, crossing.Distance, start->Surface });
        entered.erase(start);
    }
    for (const SolidCrossing& unpaired : entered)
        spans.push_back({ unpaired.Distance, unpaired.Distance, unpaired.Surface });

    std::ranges::sort(spans, {}, [](const SolidSpan& span)
                      { return std::tuple(span.Enter, -span.Leave, span.Surface.Value); });
    MergeOverlapping(spans);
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
