#include "data/DataArrayEdit.h"

#include "data/DataDocument.h"

#include <core/metadata/DataSchema.h>

#include <algorithm>
#include <utility>

bool DataArrayHasRoom(const DataFieldSchema& field, std::size_t count)
{
    return !field.MaxElements || count < *field.MaxElements;
}

DataArrayEditResult InsertDataArrayElement(JsonValue& array, const DataFieldSchema& field, std::size_t at,
                                           JsonValue element)
{
    if (!array.IsArray())
        array = JsonValue(JsonValue::Array{});
    JsonValue::Array& elements = array.AsArray();
    if (!DataArrayHasRoom(field, elements.size()))
        return DataArrayEditResult::Full;
    elements.insert(elements.begin() + static_cast<std::ptrdiff_t>(std::min(at, elements.size())), std::move(element));
    return DataArrayEditResult::Applied;
}

DataArrayEditResult DuplicateDataArrayElement(JsonValue& array, const DataFieldSchema& field, std::size_t index)
{
    if (!array.IsArray() || index >= array.AsArray().size())
        return DataArrayEditResult::OutOfRange;
    JsonValue copy = array.AsArray()[index];
    if (const DataFieldSchema* element = DataFieldElement(field))
        RemintStableKeys(copy, *element);
    return InsertDataArrayElement(array, field, index + 1, std::move(copy));
}

DataArrayEditResult DeleteDataArrayElement(JsonValue& array, std::size_t index)
{
    if (!array.IsArray() || index >= array.AsArray().size())
        return DataArrayEditResult::OutOfRange;
    array.AsArray().erase(array.AsArray().begin() + static_cast<std::ptrdiff_t>(index));
    return DataArrayEditResult::Applied;
}

DataArrayEditResult MoveDataArrayElement(JsonValue& array, std::size_t index, int places)
{
    if (!array.IsArray() || index >= array.AsArray().size() || places == 0)
        return DataArrayEditResult::OutOfRange;
    JsonValue::Array& elements = array.AsArray();
    const std::ptrdiff_t to = static_cast<std::ptrdiff_t>(index) + places;
    if (to < 0 || to >= static_cast<std::ptrdiff_t>(elements.size()))
        return DataArrayEditResult::OutOfRange;
    JsonValue moved = std::move(elements[index]);
    elements.erase(elements.begin() + static_cast<std::ptrdiff_t>(index));
    elements.insert(elements.begin() + to, std::move(moved));
    return DataArrayEditResult::Applied;
}
