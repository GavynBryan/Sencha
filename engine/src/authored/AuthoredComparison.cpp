#include <authored/AuthoredComparison.h>

#include <core/metadata/DataSchema.h>

#include <algorithm>

namespace
{
constexpr DataFieldKind kEquatableKinds[] = { DataFieldKind::String, DataFieldKind::Enum, DataFieldKind::GameplayTag,
                                              DataFieldKind::Entity };

bool NumbersCompare(double left, AuthoredCompare compare, double right)
{
    switch (compare)
    {
    case AuthoredCompare::AtLeast: return left >= right;
    case AuthoredCompare::AtMost: return left <= right;
    case AuthoredCompare::Above: return left > right;
    case AuthoredCompare::Below: return left < right;
    case AuthoredCompare::Equals: return left == right;
    case AuthoredCompare::NotEquals: return left != right;
    }
    return false;
}
} // namespace

bool AuthoredComparisonHolds(const AuthoredValue& left, AuthoredCompare compare, const AuthoredValue& right)
{
    double a = 0.0;
    double b = 0.0;
    if (left.TryGetNumber(a) && right.TryGetNumber(b))
        return NumbersCompare(a, compare, b);
    if (left.Kind() != right.Kind())
        return false;
    return (compare == AuthoredCompare::Equals && left == right)
        || (compare == AuthoredCompare::NotEquals && left != right);
}

std::string_view AuthoredComparisonRefusal(const DataFieldSchema& left, AuthoredCompare compare,
                                           const DataFieldSchema& right)
{
    const DataFieldSchema& a = UnwrapDataField(left);
    const DataFieldSchema& b = UnwrapDataField(right);
    if (IsNumberKind(a.Kind) && IsNumberKind(b.Kind))
        return {};
    if (a.Kind != b.Kind)
        return "the two are different kinds";
    if (a.Kind != DataFieldKind::Bool && std::ranges::find(kEquatableKinds, a.Kind) == std::end(kEquatableKinds))
        return "values of this kind cannot be compared";
    if (compare != AuthoredCompare::Equals && compare != AuthoredCompare::NotEquals)
        return "only numbers are more or less than each other";
    return {};
}

DataFieldSchema AuthoredComparandOf(const DataFieldSchema& left)
{
    const DataFieldSchema& shown = UnwrapDataField(left);
    DataFieldSchema field;
    field.Kind = shown.Kind == DataFieldKind::Int ? DataFieldKind::Float : shown.Kind;
    field.EnumChoices = shown.EnumChoices;
    return field;
}
