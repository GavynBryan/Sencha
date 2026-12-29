#include "data/UndeclaredDataTags.h"

#include "data/DataDocument.h"
#include "data/DataDocumentStore.h"
#include "vocabulary/TagDeclarations.h"

#include <gameplay_tags/GameplayTagDeclarations.h>

#include <algorithm>

const std::vector<DataTagUse>& UndeclaredDataTags::In(const DataDocument& document)
{
    const std::uint64_t declarations = Store.Tags() != nullptr ? Store.Tags()->Revision() : 0;
    if (StoreRevision != Store.Revision() || DeclarationsRevision != declarations)
        ByDocument.clear();
    StoreRevision = Store.Revision();
    DeclarationsRevision = declarations;
    const auto [found, added] = ByDocument.try_emplace(document.VirtualPath());
    if (added)
        found->second = Find(document);
    return found->second;
}

std::vector<std::string> UndeclaredDataTags::NamesIn(const DataDocument& document)
{
    std::vector<std::string> names;
    for (const DataTagUse& use : In(document))
        if (std::ranges::find(names, use.Tag) == names.end())
            names.push_back(use.Tag);
    return names;
}

std::vector<DataTagUse> UndeclaredDataTags::Find(const DataDocument& document) const
{
    const DataSchema* schema = Store.SchemaOf(document);
    const TagDeclarations* tags = Store.Tags();
    if (schema == nullptr || document.Data() == nullptr || tags == nullptr
        || document.Subtype() == kGameplayTagDeclarationsType)
        return {};
    std::vector<DataTagUse> uses = FindDataTagUses(*document.Data(), schema->Root);
    std::erase_if(uses, [&](const DataTagUse& use) { return tags->IsDeclared(use.Tag); });
    return uses;
}
