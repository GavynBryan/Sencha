#include <authored/AuthoredParameters.h>

#include <authored/AuthoredDataRead.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
    template<typename Record>
    DataFieldSchema RecordCards(std::string key, std::string label)
    {
        DataFieldSchema field;
        AuthoredValueTraits<std::vector<Record>>::Describe(field);
        field.Key = std::move(key);
        field.DisplayName = std::move(label);
        field.Required = false;
        field.Editor.Widget = "cards";
        field.Editor.TitleKey = "key";
        return field;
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
    if (parameter.Type == AuthoredParameterType::Number && !parameter.DefaultText.empty())
        return "a number's default is 'default'";
    if (parameter.Type != AuthoredParameterType::Number && parameter.Default != 0.0)
        return "a string's or tag's default is 'default_text'";
    return {};
}

std::string AuthoredParameterValue::Finish(AuthoredParameterValue& value)
{
    if (value.Value.has_value() == value.Text.has_value())
        return "a parameter is given a number ('value') or text ('text')";
    return {};
}

DataFieldSchema AuthoredParametersField(std::string key, std::string label)
{
    return RecordCards<AuthoredParameter>(std::move(key), std::move(label));
}

DataFieldSchema AuthoredParameterValuesField(std::string key, std::string label)
{
    return RecordCards<AuthoredParameterValue>(std::move(key), std::move(label));
}

std::string AuthoredParameterProblem(std::span<const AuthoredParameter> declared, const AuthoredParameterValue& given)
{
    const auto found = std::ranges::find(declared, given.Key, &AuthoredParameter::Key);
    if (found == declared.end())
        return "is not declared";
    if (given.Value.has_value() == given.Text.has_value())
        return "is given both a number and text, or neither";
    const bool number = found->Type == AuthoredParameterType::Number;
    if (number == given.Value.has_value())
        return {};
    return number ? "is a number, not text" : "is text, not a number";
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
    if (const JsonValue* parameters = data.Find("parameters"))
    {
        std::string problem;
        if (!CheckAndReadAuthoredData(*parameters, declared, problem, "$.parameters"))
        {
            errors.push_back(std::move(problem));
            return false;
        }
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
