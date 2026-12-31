#include "data/ArgumentFields.h"

#include "data/DataPath.h"
#include "data/MeasuredNames.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace
{
DataFieldSchema* ArgumentsIn(DataFieldSchema& record)
{
    const auto found = std::ranges::find(record.Children, "arguments", &DataFieldSchema::Key);
    return found != record.Children.end() && found->OpenMembers ? &*found : nullptr;
}

void DescribeArguments(DataFieldSchema& record, const JsonValue& value, const MeasuredNames& names)
{
    DataFieldSchema* arguments = record.Kind == DataFieldKind::Record ? ArgumentsIn(record) : nullptr;
    if (arguments == nullptr)
        return;
    if (std::optional<std::vector<DataFieldSchema>> taken = names.ArgumentsOf(record, value))
        arguments->Children = std::move(*taken);
}

DataFieldSchema& Unwrapped(DataFieldSchema& field)
{
    return field.Kind == DataFieldKind::Optional && field.Children.size() == 1 ? field.Children.front() : field;
}

struct Place
{
    DataFieldSchema* Field = nullptr;
    const JsonValue* Value = nullptr;
};

Place Follow(const Place& from, const DataPathStep& step)
{
    std::vector<DataFieldSchema>& children = from.Field->Children;
    if (step.Kind == DataPathStepKind::Member)
    {
        const auto member = std::ranges::find(children, step.Key, &DataFieldSchema::Key);
        return { .Field = member != children.end() ? &*member : nullptr,
                 .Value = from.Value->IsObject() ? from.Value->Find(step.Key) : nullptr };
    }
    if (from.Field->Kind != DataFieldKind::Array || children.empty())
        return {};
    if (step.Kind == DataPathStepKind::Keyed)
        return { .Field = &children.front(), .Value = FindKeyedElement(*from.Value, *from.Field, step.Key) };
    const bool within = from.Value->IsArray() && step.Index < from.Value->AsArray().size();
    return { .Field = &children.front(), .Value = within ? &from.Value->AsArray()[step.Index] : nullptr };
}
} // namespace

DataFieldSchema WithArgumentFields(const DataFieldSchema& record, const JsonValue& value, const MeasuredNames& names)
{
    DataFieldSchema described = record;
    DescribeArguments(described, value, names);
    return described;
}

DataFieldSchema WithArgumentFieldsAlong(const DataFieldSchema& root, const JsonValue& data, std::string_view path,
                                        const MeasuredNames& names)
{
    DataFieldSchema described = root;
    Place at{ .Field = &described, .Value = &data };
    DescribeArguments(described, data, names);
    for (const DataPathStep& step : ParseDataPath(path).value_or(std::vector<DataPathStep>{}))
    {
        at.Field = &Unwrapped(*at.Field);
        at = Follow(at, step);
        if (at.Field == nullptr || at.Value == nullptr)
            break;
        DescribeArguments(Unwrapped(*at.Field), *at.Value, names);
    }
    return described;
}
