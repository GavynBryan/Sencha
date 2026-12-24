#include <logic/steps/VerbCall.h>

#include <algorithm>
#include <format>

namespace
{
VerbBindingDesc BindingOf(const VerbCallDesc& desc, const std::string& where)
{
    VerbBindingDesc binding;
    binding.Key = where;
    binding.KeyId = MakeVerbBindingKey(binding.Key);
    binding.VerbName = desc.Verb;
    for (const AuthoredArgumentDesc& argument : desc.Arguments)
    {
        if (argument.Value.IsPlainConstant())
            binding.Give(argument.Key, argument.Value.Constant);
        else
            binding.TakeAsInput(argument.Key);
    }
    return binding;
}
} // namespace

bool ReadVerbCall(const JsonValue& authored, std::string_view member, std::string_view where, VerbCallDesc& out,
                  const AuthoredDescReading& reading)
{
    return reading.Name(authored, member, "a verb", where, out.Verb)
        && ReadAuthoredArguments(authored.Find("arguments"), where, out.Arguments, reading);
}

const VerbDefinition* CompileVerbCall(const VerbCallDesc& desc, VerbKind kind, const std::string& where,
                                      AuthoredValueCompiler& values, CompiledVerbCall& out)
{
    const VerbBindingEnvironment& bindings = values.Environment().Bindings;
    if (bindings.Verbs == nullptr)
    {
        values.Report(where, "this World declares no verbs");
        return nullptr;
    }
    std::vector<std::string> errors;
    bool ok = CompileVerbBinding(BindingOf(desc, where), bindings, out.Binding, errors);
    for (const std::string& error : errors)
        values.Report(where, error);
    const VerbDefinition* verb = ok ? bindings.Verbs->Get(out.Binding.Verb) : nullptr;
    if (verb == nullptr)
        return nullptr;
    if (verb->Kind != kind)
    {
        values.Report(where, kind == VerbKind::Instant ? "is a lease; only a graph's 'hold' step takes one"
                                                       : "is done at once; only a lease can be held");
        return nullptr;
    }
    for (const VerbCompiledInput& input : out.Binding.Inputs)
    {
        const auto argument = std::ranges::find(desc.Arguments, input.Name, &AuthoredArgumentDesc::Key);
        CompiledAuthoredValue& value = out.Inputs.emplace_back();
        ok = argument != desc.Arguments.end() && !input.Destinations.empty()
            && values.Value(argument->Value, input.Destinations.front().Expected,
                            std::format("{} argument '{}'", where, input.Name), value)
            && ok;
    }
    return ok ? verb : nullptr;
}
