#include "vocabulary/AuthoredParameterInput.h"

#include <core/text/ValueText.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace
{
double NearestAllowed(const AuthoredParameter& parameter, double number)
{
    if (parameter.Whole)
        number = std::round(number);
    if (parameter.Min)
        number = std::max(number, *parameter.Min);
    if (parameter.Max)
        number = std::min(number, *parameter.Max);
    return number;
}
} // namespace

std::string AuthoredParameterLabel(const AuthoredParameter& parameter)
{
    const std::string& name = parameter.Label.empty() ? parameter.Key : parameter.Label;
    return parameter.Units.empty() ? name : std::format("{} ({})", name, parameter.Units);
}

std::string AuthoredParameterDefaultText(const AuthoredParameter& parameter)
{
    return parameter.Type == AuthoredParameterType::Number ? std::format("{}", parameter.Default)
                                                           : parameter.DefaultText;
}

std::optional<AuthoredParameterValue> AuthoredParameterValueFrom(const AuthoredParameter& parameter,
                                                                 std::string_view text)
{
    AuthoredParameterValue given{ .Key = parameter.Key };
    if (parameter.Type != AuthoredParameterType::Number)
        given.Text = std::string(text);
    else if (const std::optional<double> number = ParseNumber(text))
        given.Value = NearestAllowed(parameter, *number);
    return AuthoredParameterProblem({ &parameter, 1 }, given).empty() ? std::optional(std::move(given)) : std::nullopt;
}
