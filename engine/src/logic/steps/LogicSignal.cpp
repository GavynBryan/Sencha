#include <logic/steps/LogicSignal.h>

bool ReadLogicSignalName(const JsonValue& authored, std::string_view member, std::string_view where,
                         AuthoredArgumentDesc& out, const AuthoredDescReading& reading)
{
    out.Key = "signal";
    out.Value.Constant.Source = VerbArgumentSource::Tag;
    return reading.Name(authored, member, "a gameplay tag", where, out.Value.Constant.Text);
}
