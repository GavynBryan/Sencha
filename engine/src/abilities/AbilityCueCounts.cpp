#include "AbilityCueCounts.h"

#include <core/hash/Fnv1a.h>

#include <algorithm>

std::uint32_t& AbilityCueCounts::BucketOf(const AbilityCueSource& source)
{
    std::uint64_t hash = kFnv1aOffsetBasis;
    HashFnv1aValue(hash, source.Actor);
    HashFnv1aValue(hash, source.Activation);
    HashFnv1aValue(hash, source.Target);
    HashFnv1aValue(hash, source.Op);
    return Buckets[hash & (Buckets.size() - 1)];
}

std::uint8_t AbilityCueCounts::CountOneMore(const AbilityCueSource& source)
{
    if (Sources.size() == Buckets.size())
        Grow();
    std::uint32_t& first = BucketOf(source);
    std::uint32_t at = first;
    while (at != kNone && Sources[at].Source != source)
        at = Sources[at].NextInBucket;
    if (at == kNone)
    {
        at = static_cast<std::uint32_t>(Sources.size());
        Sources.push_back({ .Source = source, .NextInBucket = first });
        first = at;
    }
    const std::uint8_t before = Sources[at].Count;
    Sources[at].Count = static_cast<std::uint8_t>(std::min(before + 1, 0xFF));
    return before;
}

void AbilityCueCounts::Clear()
{
    for (const Counted& counted : Sources)
        BucketOf(counted.Source) = kNone;
    Sources.clear();
}

void AbilityCueCounts::Grow()
{
    Buckets.assign(std::max<std::size_t>(Buckets.size() * 2, 64), kNone);
    for (std::uint32_t at = 0; at < Sources.size(); ++at)
    {
        std::uint32_t& first = BucketOf(Sources[at].Source);
        Sources[at].NextInBucket = first;
        first = at;
    }
}
