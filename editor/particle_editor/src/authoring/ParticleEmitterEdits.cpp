#include "authoring/ParticleEmitterEdits.h"

#include "data/DataPath.h"
#include "data/JsonObjectEdit.h"
#include "identity/RandomKey.h"

#include <particles/ParticleEffect.h>

#include <format>
#include <utility>

namespace
{
JsonValue::Array* Emitters(JsonValue& data)
{
    JsonValue* emitters = FindMember(data, "emitters");
    return emitters != nullptr && emitters->IsArray() ? &emitters->AsArray() : nullptr;
}

const JsonValue::Array* Emitters(const JsonValue& data)
{
    const JsonValue* emitters = FindMember(data, "emitters");
    return emitters != nullptr && emitters->IsArray() ? &emitters->AsArray() : nullptr;
}

JsonValue Range(double least, double most)
{
    return JsonValue(JsonValue::Array{ JsonValue(least), JsonValue(most) });
}

JsonValue Sparks()
{
    return JsonValue(JsonValue::Object{
        { "key", JsonValue(MintStableKey()) },
        { "name", JsonValue("sparks") },
        { "bursts", JsonValue(JsonValue::Array{ JsonValue(JsonValue::Object{ { "count", JsonValue(24.0) } }) }) },
        { "lifetime", Range(0.4, 0.8) },
        { "shape", JsonValue("cone") },
        { "angle", JsonValue(35.0) },
        { "speed", Range(2.0, 4.0) },
        { "size", Range(0.05, 0.1) },
        { "gravity", JsonValue(0.5) },
        { "opacity_over_life",
          JsonValue(JsonValue::Array{ JsonValue(JsonValue::Object{ { "at", JsonValue(0.0) }, { "value", JsonValue(1.0) } }),
                                      JsonValue(JsonValue::Object{ { "at", JsonValue(1.0) }, { "value", JsonValue(0.0) } }) }) },
    });
}
} // namespace

std::size_t ParticleEmitterCount(const JsonValue& data)
{
    const JsonValue::Array* emitters = Emitters(data);
    return emitters != nullptr ? emitters->size() : 0;
}

const JsonValue* ParticleEmitterAt(const JsonValue& data, std::size_t index)
{
    const JsonValue::Array* emitters = Emitters(data);
    return emitters != nullptr && index < emitters->size() ? &(*emitters)[index] : nullptr;
}

std::string ParticleEmitterKey(const JsonValue& data, std::size_t index)
{
    const JsonValue* emitter = ParticleEmitterAt(data, index);
    return emitter != nullptr ? ReadMemberString(*emitter, "key") : std::string{};
}

std::optional<std::size_t> FindParticleEmitter(const JsonValue& data, std::string_view key)
{
    if (key.empty())
        return std::nullopt;
    for (std::size_t index = 0; index < ParticleEmitterCount(data); ++index)
        if (ParticleEmitterKey(data, index) == key)
            return index;
    return std::nullopt;
}

std::string ParticleEmitterLabel(const JsonValue& data, std::size_t index)
{
    const JsonValue* emitter = ParticleEmitterAt(data, index);
    std::string name = emitter != nullptr ? ReadMemberString(*emitter, "name") : std::string{};
    return name.empty() ? std::format("Emitter {}", index + 1) : name;
}

bool IsParticleEmitterEnabled(const JsonValue& data, std::size_t index)
{
    const JsonValue* emitter = ParticleEmitterAt(data, index);
    const JsonValue* enabled = emitter != nullptr ? FindMember(*emitter, "enabled") : nullptr;
    return enabled == nullptr || !enabled->IsBool() || enabled->AsBool();
}

std::string ParticleEmitterPath(std::size_t index)
{
    return std::format("{}.emitters[{}]", kDataPathRoot, index);
}

bool KeyParticleEmitters(JsonValue& data)
{
    JsonValue::Array* emitters = Emitters(data);
    if (emitters == nullptr)
        return false;
    bool minted = false;
    for (JsonValue& emitter : *emitters)
        if (emitter.IsObject() && ReadMemberString(emitter, "key").empty())
        {
            SetMember(emitter, "key", JsonValue(MintStableKey()));
            minted = true;
        }
    return minted;
}

std::optional<std::size_t> AddParticleEmitter(JsonValue& data, std::optional<std::size_t> after)
{
    if (FindMember(data, "emitters") == nullptr)
        SetMember(data, "emitters", JsonValue(JsonValue::Array{}));
    JsonValue::Array* emitters = Emitters(data);
    if (emitters == nullptr || emitters->size() >= kMaxParticleEmitters)
        return std::nullopt;
    (void)KeyParticleEmitters(data);
    const std::size_t index = after && *after < emitters->size() ? *after + 1 : emitters->size();
    emitters->insert(emitters->begin() + static_cast<std::ptrdiff_t>(index), Sparks());
    return index;
}

std::optional<std::size_t> DuplicateParticleEmitter(JsonValue& data, std::size_t index)
{
    JsonValue::Array* emitters = Emitters(data);
    if (emitters == nullptr || index >= emitters->size() || emitters->size() >= kMaxParticleEmitters)
        return std::nullopt;
    (void)KeyParticleEmitters(data);
    JsonValue copy = (*emitters)[index];
    SetMember(copy, "key", JsonValue(MintStableKey()));
    SetMember(copy, "name", JsonValue(std::format("{} copy", ParticleEmitterLabel(data, index))));
    emitters->insert(emitters->begin() + static_cast<std::ptrdiff_t>(index + 1), std::move(copy));
    return index + 1;
}

bool RemoveParticleEmitter(JsonValue& data, std::size_t index)
{
    JsonValue::Array* emitters = Emitters(data);
    if (emitters == nullptr || index >= emitters->size())
        return false;
    (void)KeyParticleEmitters(data);
    emitters->erase(emitters->begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

bool MoveParticleEmitter(JsonValue& data, std::size_t index, int places)
{
    JsonValue::Array* emitters = Emitters(data);
    const std::ptrdiff_t to = static_cast<std::ptrdiff_t>(index) + places;
    if (emitters == nullptr || index >= emitters->size() || places == 0 || to < 0
        || to >= static_cast<std::ptrdiff_t>(emitters->size()))
        return false;
    (void)KeyParticleEmitters(data);
    JsonValue moved = std::move((*emitters)[index]);
    emitters->erase(emitters->begin() + static_cast<std::ptrdiff_t>(index));
    emitters->insert(emitters->begin() + to, std::move(moved));
    return true;
}

bool SetParticleEmitterEnabled(JsonValue& data, std::size_t index, bool enabled)
{
    JsonValue::Array* emitters = Emitters(data);
    if (emitters == nullptr || index >= emitters->size() || !(*emitters)[index].IsObject()
        || IsParticleEmitterEnabled(data, index) == enabled)
        return false;
    if (enabled)
        EraseMember((*emitters)[index], "enabled");
    else
        SetMember((*emitters)[index], "enabled", JsonValue(false));
    return true;
}

JsonValue NewParticleEffectData()
{
    return JsonValue(JsonValue::Object{ { "emitters", JsonValue(JsonValue::Array{ Sparks() }) } });
}
