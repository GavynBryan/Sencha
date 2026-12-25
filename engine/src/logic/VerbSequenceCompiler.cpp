#include <logic/VerbSequenceCompiler.h>

#include <string>
#include <vector>

namespace
{
std::vector<AuthoredName> NamesOf(std::span<const SequencePort> ports, std::span<const std::string> slots)
{
    std::vector<AuthoredName> names;
    for (const SequencePort& port : ports)
        names.push_back({ .Kind = AuthoredNameKind::Port,
                          .Name = std::string(port.Name),
                          .Field = SequencePortField(port),
                          .Input = static_cast<std::uint16_t>(names.size()) });
    for (const std::string& slot : slots)
        names.push_back({ .Kind = AuthoredNameKind::Slot,
                          .Name = slot,
                          .Field = MakeDataField(DataFieldKind::Entity, slot, {}),
                          .Input = static_cast<std::uint16_t>(names.size()) });
    return names;
}
} // namespace

void CompileVerbSequence(const VerbSequenceDesc& desc,
                         const VerbSequenceEnvironment& environment,
                         CompiledVerbSequence& out,
                         std::vector<std::string>& diagnostics)
{
    out = {};
    out.Ports = static_cast<std::uint16_t>(environment.Ports.size());
    out.Slots = desc.Slots;
    const std::vector<AuthoredName> names = NamesOf(environment.Ports, desc.Slots);
    LogicStepCompiler steps(environment.Steps, static_cast<std::uint16_t>(names.size()), diagnostics);
    out.Required = steps.ValuesOver(names).EachCondition(desc.Conditions, "condition");
    steps.Append({ .Steps = desc.Commands, .Names = names, .States = {}, .Path = {} });
    if (steps.CheckRoom())
        out.Table = steps.Take();
    else
        out.Required.clear();
}
