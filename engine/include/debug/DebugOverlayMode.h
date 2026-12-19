#pragma once

#include <cstdint>

enum class DebugOverlayMode : std::uint8_t
{
	// Nothing is drawn and ImGui does no work.
	Hidden,
	// The overlay is closed, but at least one open window is pinned and drawn over the
	// game.
	Passive,
	// The overlay is open: it draws its toolbar and windows, and takes the pointer,
	// keys and text of the application's window.
	Interactive,
};

[[nodiscard]] constexpr bool TakesInput(DebugOverlayMode mode)
{
	return mode == DebugOverlayMode::Interactive;
}
