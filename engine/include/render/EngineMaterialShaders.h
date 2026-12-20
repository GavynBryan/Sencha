#pragma once

#include <string_view>

class MaterialShaderCatalog;

// The top of a fluid volume: engine/shaders/sencha_fluid_surface.frag.glsl.
inline constexpr std::string_view kFluidSurfaceShaderName = "sencha.fluid_surface";
// Metres it may move its mesh up or down: WAVE_REACH in sencha_fluid_surface.vert.glsl.
inline constexpr float kFluidWaveReach = 0.25f;

// The material shaders the engine ships, registered before a game's own.
// Docs: docs/renderer/material-shaders.md.
void RegisterEngineMaterialShaders(MaterialShaderCatalog& catalog);
