#include <abilities/CueOccurrence.h>

#include <authored/AuthoredValueTraits.h>

#include <algorithm>
#include <array>

namespace
{
constexpr std::array kPorts{
    CuePort{ "actor", [](const CueOccurrence& cue) { return AuthoredValue::Entity(cue.Actor); } },
    CuePort{ "target", [](const CueOccurrence& cue) { return AuthoredValue::Entity(cue.Target); } },
    CuePort{ "point", [](const CueOccurrence& cue) { return AuthoredValueTraits<Vec3d>::Encode(cue.Point); } },
    CuePort{ "normal", [](const CueOccurrence& cue) { return AuthoredValueTraits<Vec3d>::Encode(cue.Normal); } },
    CuePort{ "seed", [](const CueOccurrence& cue) { return AuthoredValue::Int(cue.Seed); } },
    CuePort{ "count", [](const CueOccurrence& cue) { return AuthoredValue::Int(cue.Count); } },
    CuePort{ "strength", [](const CueOccurrence& cue) { return AuthoredValue::Float(cue.Strength); } },
};
} // namespace

std::span<const CuePort> CuePorts()
{
    return kPorts;
}

const CuePort* FindCuePort(std::string_view name)
{
    const auto port = std::ranges::find(kPorts, name, &CuePort::Name);
    return port != kPorts.end() ? &*port : nullptr;
}
