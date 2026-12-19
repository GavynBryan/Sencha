#pragma once

#include <cstdint>

enum class DebugOverlayMode : std::uint8_t
{
	// Nothing is drawn and ImGui does no work.
	Hidden,
	// The overlay is closed, but windows kept on screen are drawn over the game.
	Passive,
	// The overlay is open: it draws its toolbar and windows, and takes the
	// window's pointer, keys and text.
	Interactive,
};

[[nodiscard]] constexpr bool TakesInput(DebugOverlayMode mode)
{
	return mode == DebugOverlayMode::Interactive;
}
