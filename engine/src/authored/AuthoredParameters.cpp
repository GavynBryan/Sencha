#include <authored/AuthoredParameters.h>

#include <authored/AuthoredDataRead.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace
{
    [[nodiscard]] bool IsWhole(double value) { return value == std::floor(value); }

    // Empty, or why the parameter may not be the number `value`.
    std::string NumberProblem(const AuthoredParameter& parameter, double value)
    {
        if (parameter.Whole && !IsWhole(value))
            return std::format("is {}, not a whole number", value);
        if (parameter.Min && value < *parameter.Min)
            return std::format("is {}, below its least of {}", value, *parameter.Min);
        if (parameter.Max && value > *parameter.Max)
            return std::format("is {}, above its most of {}", value, *parameter.Max);
        return {};
    }

    std::string NumberDeclarationProblem(const AuthoredParameter& parameter)
    {
        if (!parameter.DefaultText.empty())
            return "a number's default is 'default'";
        if (parameter.Min && parameter.Max && *parameter.Min > *parameter.Max)
            return "'min' exceeds 'max'";
        if (parameter.Whole && (!IsWhole(parameter.Min.value_or(0.0)) || !IsWhole(parameter.Max.value_or(0.0))))
            return "a whole number's 'min' and 'max' are whole";
        const std::string problem = NumberProblem(parameter, parameter.Default);
        return problem.empty() ? problem : "its default " + problem;
    }

    std::string TextDeclarationProblem(const AuthoredParameter& parameter)
    {
        if (parameter.Default != 0.0)
            return "a string's or tag's default is 'default_text'";
        if (parameter.Min || parameter.Max || parameter.Whole || !parameter.Units.empty())
            return "only a number has 'min', 'max', 'whole' and 'units'";
        return {};
    }

    JsonValue ValueOf(const AuthoredParameter& declared, std::span<const AuthoredParameterValue> given)
    {
        const auto set = std::ranges::find(given, declared.Key, &AuthoredParameterValue::Key);
        if (declared.Type == AuthoredParameterType::Number)
            return JsonValue(set != given.end() ? set->Value.value_or(declared.Default) : declared.Default);
        return JsonValue(set != given.end() ? set->Text.value_or(declared.DefaultText) : declared.DefaultText);
    }

    class Filler
    {
    public:
        Filler(std::span<const AuthoredParameter> declared, std::span<const AuthoredParameterValue> given,
               AuthoredParameterFill& out, std::vector<std::string>& errors)
            : Declared(declared)
            , Given(given)
            , Out(out)
            , Errors(errors)
        {
        }

        JsonValue Filled(const JsonValue& value, const std::string& path)
        {
            if (const std::string* key = DataParameterName(value))
                return Parameter(*key, path);
            if (value.IsObject())
            {
                JsonValue::Object members;
                for (const auto& [name, member] : value.AsObject())
                    members.emplace_back(name, Filled(member, path + "." + name));
                return JsonValue(std::move(members));
            }
            if (value.IsArray())
            {
                JsonValue::Array elements;
                for (const JsonValue& element : value.AsArray())
                    elements.push_back(Filled(element, std::format("{}[{}]", path, elements.size())));
                return JsonValue(std::move(elements));
            }
            return value;
        }

    private:
        JsonValue Parameter(const std::string& key, const std::string& path)
        {
            const auto declared = std::ranges::find(Declared, key, &AuthoredParameter::Key);
            if (declared == Declared.end())
            {
                Errors.push_back(std::format("{}: no parameter '{}' is declared", path, key));
                return JsonValue{};
            }
            Out.Uses.push_back({ .Path = path, .Key = key });
            return ValueOf(*declared, Given);
        }

        std::span<const AuthoredParameter> Declared;
        std::span<const AuthoredParameterValue> Given;
        AuthoredParameterFill& Out;
        std::vector<std::string>& Errors;
    };
}

std::string AuthoredParameter::Finish(AuthoredParameter& parameter)
{
    return parameter.Type == AuthoredParameterType::Number ? NumberDeclarationProblem(parameter)
                                                           : TextDeclarationProblem(parameter);
}

std::string AuthoredParameterValue::Finish(AuthoredParameterValue& value)
{
    if (value.Value.has_value() == value.Text.has_value())
        return "a parameter is given a number ('value') or text ('text')";
    return {};
}

DataFieldSchema AuthoredParametersField(std::string key, std::string label)
{
    return AuthoredRecordCards<AuthoredParameter>(std::move(key), std::move(label));
}

DataFieldSchema AuthoredParameterValuesField(std::string key, std::string label, std::string declaredBy)
{
    DataFieldSchema field = AuthoredRecordCards<AuthoredParameterValue>(std::move(key), std::move(label));
    field.Reference.ParametersOf = std::move(declaredBy);
    return field;
}

bool ReadDeclaredParameters(const JsonValue& data, std::vector<AuthoredParameter>& out, std::string& error)
{
    out.clear();
    const JsonValue* parameters = data.IsObject() ? data.Find("parameters") : nullptr;
    return parameters == nullptr || CheckAndReadAuthoredData(*parameters, out, error, "$.parameters");
}

std::string AuthoredParameterProblem(std::span<const AuthoredParameter> declared, const AuthoredParameterValue& given)
{
    const auto found = std::ranges::find(declared, given.Key, &AuthoredParameter::Key);
    if (found == declared.end())
        return "is not declared";
    if (given.Value.has_value() == given.Text.has_value())
        return "is given both a number and text, or neither";
    const bool number = found->Type == AuthoredParameterType::Number;
    if (number != given.Value.has_value())
        return number ? "is a number, not text" : "is text, not a number";
    return number ? NumberProblem(*found, *given.Value) : std::string{};
}

bool FillAuthoredParameters(const JsonValue& document, std::span<const AuthoredParameter> declared,
                            std::span<const AuthoredParameterValue> given, AuthoredParameterFill& out,
                            std::vector<std::string>& errors)
{
    const std::size_t before = errors.size();
    for (const AuthoredParameterValue& value : given)
        if (const std::string problem = AuthoredParameterProblem(declared, value); !problem.empty())
            errors.push_back(std::format("parameter '{}' {}", value.Key, problem));
    out = AuthoredParameterFill{};
    out.Document = Filler(declared, given, out, errors).Filled(document, "$");
    return errors.size() == before;
}

bool CheckAndFillAuthoredParameters(const JsonValue& data, DataSchema schema, std::span<const AuthoredParameterValue> given,
                                    std::vector<AuthoredParameter>& declared, AuthoredParameterFill& out,
                                    std::vector<std::string>& errors)
{
    std::vector<DataValidationError> problems;
    if (!ValidateDataAgainstSchema(data, schema, problems))
    {
        errors.push_back(FormatDataValidationErrors(problems));
        return false;
    }
    if (std::string problem; !ReadDeclaredParameters(data, declared, problem))
    {
        errors.push_back(std::move(problem));
        return false;
    }
    if (!FillAuthoredParameters(data, declared, given, out, errors))
        return false;
    schema.NumbersNameParameters = false;
    if (ValidateDataAgainstSchema(out.Document, schema, problems))
        return true;
    for (DataValidationError& problem : problems)
        problem.Message += AuthoredParametersSettingText(out.Uses, problem.Path);
    errors.push_back(FormatDataValidationErrors(problems));
    return false;
}

std::string AuthoredParametersSettingText(std::span<const AuthoredParameterUse> uses, std::string_view path)
{
    std::vector<std::string_view> keys;
    for (const AuthoredParameterUse& use : uses)
        if (DataPathIsUnder(use.Path, path) && std::ranges::find(keys, use.Key) == keys.end())
            keys.push_back(use.Key);
    if (keys.empty())
        return {};
    std::string text = " (set by ";
    for (const std::string_view key : keys)
        text += std::format("{}'{}'", key == keys.front() ? "" : ", ", key);
    return text + ")";
}
