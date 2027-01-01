#include "decision/DecisionProfileData.h"

#include "data/DataDocumentStore.h"

#include <authored/AuthoredDataRead.h>
#include <core/metadata/DataSchema.h>

#include <algorithm>

bool HoldsDecisionProfile(const DataSchema& schema)
{
    DataFieldSchema profile;
    AuthoredValueTraits<DecisionProfile>::Describe(profile);
    return std::ranges::all_of(profile.Children, [&](const DataFieldSchema& field) {
        const auto held = std::ranges::find(schema.Root.Children, field.Key, &DataFieldSchema::Key);
        return held != schema.Root.Children.end() && held->Kind == field.Kind;
    });
}

std::vector<std::string> DecisionProfileTypes(const DataSchemaRegistry& schemas)
{
    std::vector<std::string> types;
    for (const DataSchema& schema : schemas.Entries())
        if (HoldsDecisionProfile(schema))
            types.push_back(schema.TypeName);
    return types;
}

std::optional<DecisionProfile> ReadDecisionProfile(const DataDocumentStore& documents, std::string_view virtualPath)
{
    if (const DataDocument* open = documents.Find(virtualPath); open != nullptr && !open->ValidationErrors().empty())
        return std::nullopt;
    const std::optional<JsonValue> data = documents.ComposedData(virtualPath);
    DecisionProfile profile;
    AuthoredDataReading reading;
    if (!data || !AuthoredValueTraits<DecisionProfile>::ReadData(*data, profile, reading))
        return std::nullopt;
    return profile;
}
