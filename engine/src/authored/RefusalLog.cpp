#include <authored/RefusalLog.h>

#include <core/hash/Fnv1a.h>

#include <algorithm>

RefusalLog::Verdict RefusalLog::Ask(std::initializer_list<std::uint64_t> what)
{
    if (!On || SaidFull)
        return Verdict::Known;
    std::uint64_t hash = kFnv1aOffsetBasis;
    for (const std::uint64_t part : what)
        HashFnv1aValue(hash, part);
    const auto end = Seen.begin() + static_cast<std::ptrdiff_t>(Count);
    if (std::find(Seen.begin(), end, hash) != end)
        return Verdict::Known;
    if (Count == Seen.size())
    {
        SaidFull = true;
        return Verdict::Full;
    }
    Seen[Count++] = hash;
    return Verdict::New;
}

void RefusalLog::Clear()
{
    Count = 0;
    SaidFull = false;
}
