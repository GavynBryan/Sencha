#pragma once

#include <core/json/JsonValue.h>

#include <cstdint>
#include <string_view>

class DataSubtypeAuthoringRegistry;
struct DataFieldSchema;

// Where an emitter's curves over life are edited: as fields, or in lanes of
// their own that show them, as the particle workspace's do.
enum class ParticleCurveFields : std::uint8_t
{
    AsFields,
    InLanes,
};

// How a particle effect's fields read wherever it is shown: grouped as a
// designer looks for them, each offered only where it applies, and the blend
// named for what it does.
void RegisterParticleSubtypeAuthoring(DataSubtypeAuthoringRegistry& registry,
                                      ParticleCurveFields curves = ParticleCurveFields::AsFields);

// Whether an emitter's setting is shown: it applies (ParticleEmitterFieldUse), or it
// holds something other than its schema default, so the compiler's refusal has a row.
[[nodiscard]] bool IsParticleEmitterFieldOffered(const JsonValue& emitter, const DataFieldSchema& emitterSchema,
                                                 std::string_view member);
