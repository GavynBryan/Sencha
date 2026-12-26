#include "logic/LogicGraphReadings.h"

#include "data/DataDocument.h"
#include "data/DataDocumentStore.h"
#include "logic/LogicGraphAdvice.h"
#include "logic/LogicGraphCheck.h"
#include "vocabulary/ProjectVocabulary.h"

#include <assets/runtime/RuntimeAssets.h>

#include <utility>

bool LogicGraphReadings::Stands(const LogicGraphReading& reading) const
{
    return reading.Names == Vocabulary.Revision() && reading.Documents == Documents.Revision();
}

std::shared_ptr<const LogicGraphReading> LogicGraphReadings::Of(const DataDocument& document)
{
    const JsonValue* data = document.WholeData();
    if (data == nullptr)
        return nullptr;
    // Asked first: it is what declares the names again, under a new revision.
    const VocabularyCatalog& names = Vocabulary.Names();
    const std::string& path = document.VirtualPath();
    if (const auto found = ByPath.find(path);
        found != ByPath.end() && Stands(*found->second) && found->second->Revision == document.Revision())
        return found->second;
    std::erase_if(ByPath, [&](const auto& read) { return !Stands(*read.second); });
    auto outline = std::make_unique<LogicGraphOutline>(*data, names, LogicGraphsIn(Documents));
    std::vector<DataValidationError> advice = AdviseOnLogicGraph(*data, outline->Names());
    auto reading = std::make_shared<LogicGraphReading>(LogicGraphReading{
        .Path = path, .Data = *data, .Outline = std::move(outline),
        .Problems = CheckLogicGraph(*data, path, names.Names(), Assets.Registry, Documents),
        .Advice = std::move(advice),
        .Revision = document.Revision(), .Names = Vocabulary.Revision(), .Documents = Documents.Revision() });
    ByPath.insert_or_assign(path, reading);
    return reading;
}

LogicGraphOutline LogicGraphReadings::OutlineOf(const JsonValue& data)
{
    return LogicGraphOutline(data, Vocabulary.Names(), LogicGraphsIn(Documents));
}

void LogicGraphReadings::Forget()
{
    Vocabulary.Forget();
}
