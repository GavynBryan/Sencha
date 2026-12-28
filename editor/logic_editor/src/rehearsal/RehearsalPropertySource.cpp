#include "rehearsal/RehearsalPropertySource.h"

#include "data/DataDocumentStore.h"

#include <format>

std::vector<std::string> RehearsalPropertySource::Candidates(std::string_view key) const
{
    return Documents.AssetPathsFor(Nodes(), key);
}

std::string RehearsalPropertySource::SecondsText(std::uint64_t tick) const
{
    return std::format("{:.2f} s", static_cast<double>(tick) * Rehearsal->Stage().Recording().TickSeconds());
}
