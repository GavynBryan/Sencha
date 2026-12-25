#include <logic/VerbSequence.h>

#include <logic/steps/LogicStepReader.h>

#include <array>

bool ReadVerbSequence(const JsonValue& authored,
                      VerbSequenceDesc& out,
                      std::vector<AssetRef>& dependencies,
                      std::vector<std::string>& errors)
{
    static constexpr std::array<std::string_view, 2> kMembers = { "conditions", "commands" };
    if (!authored.IsObject())
    {
        errors.push_back("a sequence is {\"conditions\": [...], \"commands\": [...]}");
        return false;
    }
    const AuthoredDescReading reading{ dependencies, errors, &out.Slots };
    const bool known = reading.OnlyMembers(authored, kMembers, "sequence");
    const bool conditions = ReadAuthoredConditions(authored, "conditions", "condition", out.Conditions, reading);
    // What is not known may be the conditions, misspelled.
    if (!known)
        out.Conditions.emplace_back().Form = AuthoredConditionForm::Unreadable;
    return ReadLogicCommands(authored.Find("commands"), out.Commands, reading) && conditions && known;
}

DataFieldSchema SequencePortField(const SequencePort& port)
{
    DataFieldSchema field;
    field.Kind = port.Kind;
    field.VectorLength = port.VectorLength;
    field.EnumChoices.assign(port.Choices.begin(), port.Choices.end());
    return field;
}

JsonValue EmptyVerbSequence()
{
    return JsonValue(JsonValue::Object{ { "conditions", JsonValue(JsonValue::Array{}) },
                                        { "commands", JsonValue(JsonValue::Array{}) } });
}
