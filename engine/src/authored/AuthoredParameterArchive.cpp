#include <authored/AuthoredParameterArchive.h>

#include <cstddef>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kKey = "key";
constexpr std::string_view kValue = "value";
constexpr std::string_view kText = "text";
} // namespace

void WriteAuthoredParameterValues(IWriteArchive& archive, std::string_view field,
                                  std::span<const AuthoredParameterValue> given)
{
    if (given.empty())
        return;
    archive.BeginArray(field, given.size());
    for (const AuthoredParameterValue& parameter : given)
    {
        archive.BeginObject(std::string_view{});
        archive.Field(kKey, std::string_view(parameter.Key));
        if (parameter.Text)
            archive.Field(kText, std::string_view(*parameter.Text));
        else
            archive.Field(kValue, parameter.Value.value_or(0.0));
        archive.End();
    }
    archive.End();
}

void ReadAuthoredParameterValues(IReadArchive& archive, std::string_view field,
                                 std::vector<AuthoredParameterValue>& out)
{
    if (!archive.HasField(field))
        return;
    std::size_t count = 0;
    archive.BeginArray(field, count);
    for (std::size_t i = 0; i < count && archive.Ok(); ++i)
    {
        AuthoredParameterValue parameter;
        archive.BeginObject(std::string_view{});
        archive.Field(kKey, parameter.Key);
        if (archive.HasField(kText))
            archive.Field(kText, parameter.Text.emplace());
        else
            archive.Field(kValue, parameter.Value.emplace());
        archive.End();
        out.push_back(std::move(parameter));
    }
    archive.End();
}

DataFieldSchema AuthoredParameterValuesComposition(std::string_view field)
{
    return std::move(MakeKeyedListRecordSchema(std::string(field), std::string(kKey)).Children.front());
}
