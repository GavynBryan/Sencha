#include <assets/data/DataType.h>

#include <vector>

std::string CheckDataTypeValue(const JsonValue& data, const DataSchema& schema, std::string_view at)
{
    std::vector<DataValidationError> errors;
    if (ValidateDataAgainstSchema(data, schema, errors))
        return {};
    for (DataValidationError& error : errors)
        error.Path = std::string(at) + (error.Path.size() <= 1 ? std::string() : error.Path.substr(1));
    return FormatDataValidationErrors(errors);
}
