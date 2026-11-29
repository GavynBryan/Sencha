#pragma once

#include <core/json/JsonValue.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// Edits to a particle effect's data object, each one step when the workbench
// applies it. An edit that moves emitters keys every one that has none; a
// refused edit leaves `data` unchanged.

[[nodiscard]] std::size_t ParticleEmitterCount(const JsonValue& data);
[[nodiscard]] const JsonValue* ParticleEmitterAt(const JsonValue& data, std::size_t index);
[[nodiscard]] std::string ParticleEmitterKey(const JsonValue& data, std::size_t index);
[[nodiscard]] std::optional<std::size_t> FindParticleEmitter(const JsonValue& data, std::string_view key);
// Its name, else "Emitter n".
[[nodiscard]] std::string ParticleEmitterLabel(const JsonValue& data, std::size_t index);
[[nodiscard]] bool IsParticleEmitterEnabled(const JsonValue& data, std::size_t index);
// "$.data.emitters[i]".
[[nodiscard]] std::string ParticleEmitterPath(std::size_t index);

// Mints a key for every emitter without one; whether any was minted.
bool KeyParticleEmitters(JsonValue& data);

// A small burst of sparks, after the emitter `after` or last; its index, or
// none at the effect's emitter limit.
[[nodiscard]] std::optional<std::size_t> AddParticleEmitter(JsonValue& data, std::optional<std::size_t> after);
// A copy just after it, keyed afresh and named as a copy; its index.
[[nodiscard]] std::optional<std::size_t> DuplicateParticleEmitter(JsonValue& data, std::size_t index);
bool RemoveParticleEmitter(JsonValue& data, std::size_t index);
// Moved one place earlier (negative) or later; false at either end.
bool MoveParticleEmitter(JsonValue& data, std::size_t index, int places);
bool SetParticleEmitterEnabled(JsonValue& data, std::size_t index, bool enabled);

// What a new effect starts as: one emitter, so it compiles and shows at once.
[[nodiscard]] JsonValue NewParticleEffectData();
