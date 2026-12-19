#pragma once

#include <SDL3/SDL_events.h>
#include <imgui.h>

#include <cstdint>
#include <optional>

// The key ImGui knows a press by; ImGuiKey_None for one it has no name for.
[[nodiscard]] ImGuiKey ToImGuiKey(const SDL_KeyboardEvent& press);

[[nodiscard]] std::optional<ImGuiMouseButton> ToImGuiMouseButton(std::uint8_t sdlButton);
