#include "authoring/ParticleExplorers.h"

#include "authoring/ParticleEmitterEdits.h"

#include <charconv>

std::vector<OutlineNode> ParticleEmitterNodes(const JsonValue& data, std::optional<std::size_t> selected)
{
    std::vector<OutlineNode> nodes;
    for (std::size_t index = 0; index < ParticleEmitterCount(data); ++index)
        nodes.push_back({ .Key = std::to_string(index),
                          .Label = ParticleEmitterLabel(data, index),
                          .Current = selected == index,
                          .Marks = { IsParticleEmitterEnabled(data, index) ? IconId::Eye : IconId::EyeOff } });
    return nodes;
}

std::optional<std::size_t> ParticleEmitterOfNode(std::string_view key)
{
    std::size_t index = 0;
    const auto parsed = std::from_chars(key.data(), key.data() + key.size(), index);
    if (parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size())
        return std::nullopt;
    return index;
}
