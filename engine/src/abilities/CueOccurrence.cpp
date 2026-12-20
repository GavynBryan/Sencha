#include <abilities/CueOccurrence.h>

#include <algorithm>
#include <array>

namespace
{
AuthoredValue VectorOf(const Vec3d& value)
{
    return AuthoredValue::Vector({ .Components = { value.X, value.Y, value.Z, 0.0 }, .Length = 3 });
}

constexpr std::array kPorts{
    CuePort{ "actor", [](const CueOccurrence& cue) { return AuthoredValue::Entity(cue.Actor); } },
    CuePort{ "target", [](const CueOccurrence& cue) { return AuthoredValue::Entity(cue.Target); } },
    CuePort{ "point", [](const CueOccurrence& cue) { return VectorOf(cue.Point); } },
    CuePort{ "normal", [](const CueOccurrence& cue) { return VectorOf(cue.Normal); } },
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
