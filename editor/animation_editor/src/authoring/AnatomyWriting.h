#pragma once

#include <core/json/JsonValue.h>

#include <string_view>
#include <utility>

class DataDocument;
struct AnatomyData;
struct AnatomyPart;
struct DataSchema;

// Writes changes to a body into an anatomy document's root: only what changed, each value beside what else the document
// says there, and in a variant only what differs from what it extends. Lengths are kept to a millimetre and angles to
// a tenth of a degree.
class AnatomyWriting
{
public:
    // The document as it was before any of the changes; `schema` is the anatomy's.
    AnatomyWriting(const DataDocument& document, const DataSchema& schema);

    void Change(const AnatomyData& before, const AnatomyData& after);
    // Those that hang from it follow. False for a name taken, or one the document inherits.
    [[nodiscard]] bool Rename(std::string_view part, std::string_view name);
    void SetMass(float kilograms);

    [[nodiscard]] JsonValue TakeRoot() && { return std::move(Root); }

private:
    [[nodiscard]] JsonValue* Locate(std::string_view path);
    void Set(std::string_view path, JsonValue value);
    void Remove(std::string_view path);
    void AddPart(const AnatomyData& after, const AnatomyPart& part);
    void ChangePart(const AnatomyData& before, const AnatomyPart& old, const AnatomyData& after, const AnatomyPart& part);
    void ChangeShapes(const AnatomyPart& old, const AnatomyPart& part);
    // For every shape that names none of its own; an empty one is taken away.
    void SetRegion(std::string_view part, std::string_view region);

    const DataDocument& Document;
    const DataSchema& Schema;
    JsonValue Root;
};

// A whole new anatomy document's data.
[[nodiscard]] JsonValue NewAnatomyDocument(const AnatomyData& body);
