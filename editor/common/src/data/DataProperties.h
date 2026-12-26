#pragma once

#include "data/DataDocumentSet.h"
#include "data/DeclaredParameters.h"
#include "properties/PropertySource.h"

#include <core/json/JsonValue.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class DataDocument;
class DataSubtypeAuthoringRegistry;
class IDataSubtypeAuthoring;
struct DataFieldSchema;
struct DataSchema;

// A data document's "data" object as properties, laid out by its authoring
// schema and keyed by JSON path ("$.data.layers[1].speed"); each edit runs in
// the document's own transaction (editor/ARCHITECTURE.md, Data workspace).
class DataProperties final : public IPropertySource
{
public:
    // `document` names the document shown, or null for none; `subtypes`, when
    // given, add to the schema's properties for their documents. `scope`, when
    // given, names the path of the one element shown, empty for the whole
    // document; keys stay whole paths either way.
    DataProperties(DataDocumentSet& documents, std::function<DataDocument*()> document,
                   const DataSubtypeAuthoringRegistry* subtypes = nullptr, std::function<std::string()> scope = {})
        : Documents(documents)
        , Shown(std::move(document))
        , Subtypes(subtypes)
        , Scope(std::move(scope))
        , Parameters(documents.Store())
    {
    }

    [[nodiscard]] std::vector<PropertyNode> Nodes() const override;
    bool BeginEdit(std::string_view key) override;
    PropertyEditResult PreviewEdit(std::string_view key, std::string_view value) override;
    PropertyEditResult CommitEdit(std::string_view key, std::string_view value) override;
    void CancelEdit(std::string_view key) override;
    [[nodiscard]] std::vector<std::string> Candidates(std::string_view key) const override;
    PropertyEditResult Act(std::string_view key, std::string_view verb, std::string_view choice) override;

private:
    using Rewriter = std::function<PropertyEditResult(JsonValue& data, const DataDocument& document,
                                                      const DataFieldSchema& root)>;

    PropertyEditResult Rewrite(const Rewriter& rewrite, DataEdit edit);
    // The document's root with `change` applied to the value at `key`.
    PropertyEditResult Change(std::string_view key,
                              const std::function<bool(JsonValue& value, const DataFieldSchema&)>& change, DataEdit edit);
    PropertyEditResult Replace(JsonValue data, DataEdit edit);

    // What the document's subtype makes of a write or a verb, or nothing when it leaves it alone.
    std::optional<PropertyEditResult> WriteAsSubtype(const DataDocument& document, const DataSchema& schema,
                                                     std::string_view key, std::string_view value);
    std::optional<PropertyEditResult> ActAsSubtype(std::string_view key, std::string_view verb, std::string_view choice);

    // Gives the parameter that a settings row stands for a value, or takes back what was given.
    PropertyEditResult GiveParameterAt(std::string_view key, std::string_view value);
    PropertyEditResult TakeBackParameterAt(std::string_view key);

    [[nodiscard]] IDataSubtypeAuthoring* AuthoringOf(const DataDocument& document) const;

    DataDocumentSet& Documents;
    std::function<DataDocument*()> Shown;
    const DataSubtypeAuthoringRegistry* Subtypes = nullptr;
    std::function<std::string()> Scope;
    DeclaredParameters Parameters;
};

// What a field is called wherever it is shown.
[[nodiscard]] std::string DataFieldDisplayName(const DataFieldSchema& field);
