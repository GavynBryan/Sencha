#pragma once

#include <authored/AuthoredAnnotations.h>
#include <core/json/JsonValue.h>
#include <core/metadata/DataSchema.h>
#include <core/metadata/EnumSchema.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The values a definition leaves to whoever uses it. The definition declares each
// one with a default, and says { "param": "<key>" } where the value goes; a user
// gives the values it wants changed. Docs: docs/gameplay/authored-api.md, "Parameters".

enum class AuthoredParameterType : std::uint8_t
{
    Number,
    String,
    Tag,
};

template<>
struct EnumSchema<AuthoredParameterType>
{
    static constexpr std::array Values = {
        EnumValue{ AuthoredParameterType::Number, "number", "Number" },
        EnumValue{ AuthoredParameterType::String, "string", "Text" },
        EnumValue{ AuthoredParameterType::Tag, "tag", "Tag" },
    };
};

struct SENCHA_RECORD AuthoredParameter
{
    SENCHA_FIELD("key") SENCHA_LABEL("Key") SENCHA_TOOLTIP("The name the definition and its users know it by.")
    SENCHA_STABLE_KEY
    std::string Key{};

    SENCHA_FIELD("label") SENCHA_LABEL("Label") SENCHA_TOOLTIP("What the editor calls it.") SENCHA_OPTIONAL
    std::string Label{};

    SENCHA_FIELD("summary") SENCHA_LABEL("Summary") SENCHA_TOOLTIP("What changing it does, for whoever sets it.")
    SENCHA_OPTIONAL
    std::string Summary{};

    SENCHA_FIELD("type") SENCHA_LABEL("Type") SENCHA_OPTIONAL
    AuthoredParameterType Type = AuthoredParameterType::Number;

    SENCHA_FIELD("units") SENCHA_LABEL("Units") SENCHA_TOOLTIP("What the number counts: s, m, degrees.") SENCHA_OPTIONAL
    std::string Units{};

    SENCHA_FIELD("default") SENCHA_LABEL("Default") SENCHA_TOOLTIP("The number used when none is given.") SENCHA_OPTIONAL
    double Default = 0.0;

    SENCHA_FIELD("default_text") SENCHA_LABEL("Default text")
    SENCHA_TOOLTIP("The text or tag used when none is given. An empty tag is no tag.") SENCHA_OPTIONAL
    std::string DefaultText{};

    SENCHA_FIELD("min") SENCHA_LABEL("Minimum") SENCHA_TOOLTIP("The least it may be given; open when off.")
    std::optional<double> Min{};

    SENCHA_FIELD("max") SENCHA_LABEL("Maximum") SENCHA_TOOLTIP("The most it may be given; open when off.")
    std::optional<double> Max{};

    SENCHA_FIELD("whole") SENCHA_LABEL("Whole number") SENCHA_TOOLTIP("It counts something, so no fraction of one is given.")
    SENCHA_OPTIONAL
    bool Whole = false;

    // Refuses a default of the wrong kind for the type or that it could not be given, and limits on text.
    static std::string Finish(AuthoredParameter& parameter);
    bool operator==(const AuthoredParameter&) const = default;
};

// What a user gives one parameter: a number, or the text of a string or tag.
struct SENCHA_RECORD AuthoredParameterValue
{
    SENCHA_FIELD("key") SENCHA_LABEL("Key") SENCHA_TOOLTIP("The parameter it sets.") SENCHA_DECLARED_KEY
    std::string Key{};

    SENCHA_FIELD("value") SENCHA_LABEL("Value") SENCHA_TOOLTIP("The number.")
    std::optional<double> Value{};

    SENCHA_FIELD("text") SENCHA_LABEL("Text") SENCHA_TOOLTIP("The text or tag, in place of a number.")
    std::optional<std::string> Text{};

    // Refuses both and neither.
    static std::string Finish(AuthoredParameterValue& value);
    bool operator==(const AuthoredParameterValue&) const = default;
};

// The list a definition declares its parameters in, and the one a user gives them in.
// `declaredBy` is where the record names the definition, as DataReferenceConstraints::ParametersOf has it.
[[nodiscard]] DataFieldSchema AuthoredParametersField(std::string key, std::string label);
[[nodiscard]] DataFieldSchema AuthoredParameterValuesField(std::string key, std::string label,
                                                           std::string declaredBy = {});

// The `parameters` a definition's data declares, none when it has no such member. False with
// `error` when they cannot be read.
[[nodiscard]] bool ReadDeclaredParameters(const JsonValue& data, std::vector<AuthoredParameter>& out, std::string& error);

// Empty, or why `given` cannot set one of `declared`: "is not declared".
[[nodiscard]] std::string AuthoredParameterProblem(std::span<const AuthoredParameter> declared,
                                                   const AuthoredParameterValue& given);

// Where a document took a value from a parameter.
struct AuthoredParameterUse
{
    std::string Path;
    std::string Key;
};

struct AuthoredParameterFill
{
    JsonValue Document;
    std::vector<AuthoredParameterUse> Uses;
};

// `document` with every { "param": key } replaced by what was given for it, or its
// default. Collects every problem before returning false.
[[nodiscard]] bool FillAuthoredParameters(const JsonValue& document, std::span<const AuthoredParameter> declared,
                                          std::span<const AuthoredParameterValue> given, AuthoredParameterFill& out,
                                          std::vector<std::string>& errors);

// Checks `data` as `schema` has it authored, reads the `parameters` it declares, fills them
// in, and checks it again, where a number must be a number.
[[nodiscard]] bool CheckAndFillAuthoredParameters(const JsonValue& data, DataSchema schema,
                                                  std::span<const AuthoredParameterValue> given,
                                                  std::vector<AuthoredParameter>& declared, AuthoredParameterFill& out,
                                                  std::vector<std::string>& errors);

// " (set by 'a', 'b')" for the parameters used at `path` or below it, so an error
// names what an author would change; empty when there are none.
[[nodiscard]] std::string AuthoredParametersSettingText(std::span<const AuthoredParameterUse> uses, std::string_view path);

#if !defined(SENCHA_CODEGEN)
#  include <authored/AuthoredParameters.sencha.h>
#endif
