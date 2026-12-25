#include <logic/VerbSequenceCompiler.h>

#include <string>
#include <vector>

namespace
{
std::vector<AuthoredName> NamesOfPorts(std::span<const SequencePort> ports)
{
    std::vector<AuthoredName> names;
    for (const SequencePort& port : ports)
        names.push_back({ .Kind = AuthoredNameKind::Port,
                          .Name = std::string(port.Name),
                          .Field = SequencePortField(port),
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
    const std::vector<AuthoredName> ports = NamesOfPorts(environment.Ports);
    LogicStepCompiler steps(environment.Steps, out.Ports, diagnostics);
    out.Required = steps.ValuesOver(ports).EachCondition(desc.Conditions, "condition");
    steps.Append({ .Steps = desc.Commands, .Names = ports, .States = {}, .Path = {} });
    if (steps.CheckRoom())
        out.Table = steps.Take();
    else
        out.Required.clear();
}
