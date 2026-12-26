#include "problems/ProblemList.h"

#include <algorithm>

void ProblemList::Publish(std::string_view source, std::vector<Problem> problems)
{
    const std::string key(source);
    if (std::find(Order.begin(), Order.end(), key) == Order.end())
    {
        if (problems.empty())
            return;
        Order.push_back(key);
    }
    std::vector<Problem>& held = BySource[key];
    if (held == problems)
        return;
    held = std::move(problems);
    Merge();
    Observers.Notify();
}

void ProblemList::Merge()
{
    Merged.clear();
    for (const std::string& source : Order)
    {
        const auto others = static_cast<std::ptrdiff_t>(Merged.size());
        for (const Problem& problem : BySource[source])
            if (std::none_of(Merged.begin(), Merged.begin() + others,
                             [&](const Problem* other) { return *other == problem; }))
                Merged.push_back(&problem);
    }
}

std::size_t ProblemList::Count(ProblemSeverity atLeast) const
{
    return static_cast<std::size_t>(
        std::ranges::count_if(Merged, [&](const Problem* problem) { return problem->Severity >= atLeast; }));
}
