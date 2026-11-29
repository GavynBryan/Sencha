#pragma once

#include "project/ProjectFiles.h"
#include "workspaces/TreeOutline.h"

#include <core/json/JsonValue.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

[[nodiscard]] std::vector<OutlineNode> ParticleEffectNodes(std::span<const ProjectFile> effects, std::string_view open);
// Each emitter by its label, keyed by its place, with an eye that turns it on and off.
[[nodiscard]] std::vector<OutlineNode> ParticleEmitterNodes(const JsonValue& data, std::optional<std::size_t> selected);
// The emitter an outline key names.
[[nodiscard]] std::optional<std::size_t> ParticleEmitterOfNode(std::string_view key);
