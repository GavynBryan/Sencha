#include "rehearsal/RehearsalPropertySource.h"

#include "data/DataDocumentStore.h"

std::vector<std::string> RehearsalPropertySource::Candidates(std::string_view key) const
{
    return Documents.AssetPathsFor(Nodes(), key);
}
