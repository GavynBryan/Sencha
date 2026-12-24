#include <authored/AuthoredDataRead.h>

#include <vector>

std::string CheckAuthoredData(const JsonValue& value, const DataFieldSchema& field, std::string_view at)
{
    std::vector<DataValidationError> errors;
    if (NormalizeDataValue(&value, field, at, DataValueRules{}, nullptr, errors))
        return {};
    return FormatDataValidationErrors(errors);
}
