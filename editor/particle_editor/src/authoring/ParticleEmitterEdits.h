#pragma once

#include <core/json/JsonValue.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

struct DataFieldSchema;
struct DataSchema;

// Reads of a particle effect's data object, and the edits that are its own; adding,
// duplicating, removing and moving emitters are the data arrays' (data/DataArrayEdit.h).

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

bool SetParticleEmitterEnabled(JsonValue& data, std::size_t index, bool enabled);

// The array an effect's emitters are laid out by, and the record each is; null when absent.
[[nodiscard]] const DataFieldSchema* ParticleEmittersField(const DataSchema& effect);
[[nodiscard]] const DataFieldSchema* ParticleEmitterSchema(const DataSchema& effect);

// A small burst of sparks, keyed: what an added emitter starts as.
[[nodiscard]] JsonValue NewParticleEmitter();
// What a new effect starts as: one emitter, so it compiles and shows at once.
[[nodiscard]] JsonValue NewParticleEffectData();
