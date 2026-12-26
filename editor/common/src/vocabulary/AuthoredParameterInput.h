#pragma once

#include <authored/AuthoredParameters.h>

#include <optional>
#include <string>
#include <string_view>

// What a declared parameter is called, and what it may be given, in every sheet that sets one.

// By its label, or its key without one, and its units.
[[nodiscard]] std::string AuthoredParameterLabel(const AuthoredParameter& parameter);
[[nodiscard]] std::string AuthoredParameterDefaultText(const AuthoredParameter& parameter);
// `text` as a value of the parameter's type, brought within its limits: a drag stops at one. None when it is not one.
[[nodiscard]] std::optional<AuthoredParameterValue> AuthoredParameterValueFrom(const AuthoredParameter& parameter,
                                                                               std::string_view text);
