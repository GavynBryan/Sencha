#pragma once

#include "logic/LogicGraphOutline.h"

#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

class DataDocument;
class DataDocumentStore;
class ProjectVocabulary;
struct RuntimeAssets;

// A graph's document as it stood, with all it inherits, what stops it from running, and what it may still get wrong.
struct LogicGraphReading
{
    std::string Path;
    JsonValue Data;
    std::unique_ptr<LogicGraphOutline> Outline;
    std::vector<DataValidationError> Problems;
    std::vector<DataValidationError> Advice;

    std::uint64_t Revision = 0;
    std::uint64_t Names = 0;
    // The documents', since what the graphs it runs take shows here.
    std::uint64_t Documents = 0;
};

// The project's open graphs, each read once for every view of it.
class LogicGraphReadings
{
public:
    LogicGraphReadings(const RuntimeAssets& assets, const DataDocumentStore& documents, ProjectVocabulary& vocabulary)
        : Assets(assets)
        , Documents(documents)
        , Vocabulary(vocabulary)
    {
    }

    // The same one until something it was read from changes; null for a document with no data.
    [[nodiscard]] std::shared_ptr<const LogicGraphReading> Of(const DataDocument& document);
    // Of data being edited, which is no document's yet.
    [[nodiscard]] LogicGraphOutline OutlineOf(const JsonValue& data);
    // Content that declares names may have changed.
    void Forget();

    [[nodiscard]] const RuntimeAssets& ProjectAssets() const { return Assets; }
    [[nodiscard]] const DataDocumentStore& ProjectDocuments() const { return Documents; }

private:
    [[nodiscard]] bool Stands(const LogicGraphReading& reading) const;

    const RuntimeAssets& Assets;
    const DataDocumentStore& Documents;
    ProjectVocabulary& Vocabulary;
    std::map<std::string, std::shared_ptr<const LogicGraphReading>> ByPath;
};
