#pragma once

#include <core/json/JsonValue.h>

#include <string>
#include <vector>

struct DataFieldSchema;

// A gameplay tag that data names, and the path of the value that names it.
struct DataTagUse
{
    std::string Path;
    std::string Tag;
};

// Each in the order it is written. Where the schema leaves members to their reader, as a rule's arguments are, a tag is
// what `{ "tag": "x" }` and the lists of a tag query spell.
[[nodiscard]] std::vector<DataTagUse> FindDataTagUses(const JsonValue& data, const DataFieldSchema& root);
