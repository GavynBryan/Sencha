#pragma once

#include <cstdint>

class PostEffectCatalog;

// Where bloom runs among the scene effects: one below it changes the light that blooms.
inline constexpr std::int16_t kBloomOrder = -1024;

// The effects the engine ships. Docs: docs/renderer/post-effects.md.
void RegisterEnginePostEffects(PostEffectCatalog& catalog);
