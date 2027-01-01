#pragma once

#include "data/DataTagUses.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

class DataDocument;
class DataDocumentStore;

// The gameplay tags open data documents name that the project declares nowhere, looked for again only when some data
// asset or declaration changed.
class UndeclaredDataTags
{
public:
    explicit UndeclaredDataTags(const DataDocumentStore& store) : Store(store) {}

    // Empty where the store knows no declarations. Not what the document inherits: that is its base's to say. Holds
    // until the store or a declaration changes.
    [[nodiscard]] const std::vector<DataTagUse>& In(const DataDocument& document);
    // Each of them once.
    [[nodiscard]] std::vector<std::string> NamesIn(const DataDocument& document);

private:
    [[nodiscard]] std::vector<DataTagUse> Find(const DataDocument& document) const;

    const DataDocumentStore& Store;
    std::map<std::string, std::vector<DataTagUse>, std::less<>> ByDocument;
    std::uint64_t StoreRevision = 0;
    std::uint64_t DeclarationsRevision = 0;
};
