#pragma once

#include <core/logging/LogLevel.h>
#include <math/SrgbColor.h>

#include <imgui.h>

// The debug overlay's palette, and the only place its colours are written down.
// The hex is sRGB, as a colour picker shows it. The values are linear, because the
// swapchain encodes to sRGB as it is written.
namespace DebugColors
{
[[nodiscard]] inline ImVec4 FromHex(std::uint32_t rgb, float alpha = 1.0f)
{
	const Vec4 linear = SrgbHexToLinear(rgb, alpha);
	return ImVec4(linear.X, linear.Y, linear.Z, linear.W);
}

[[nodiscard]] inline ImVec4 WithAlpha(const ImVec4& color, float alpha)
{
	return ImVec4(color.x, color.y, color.z, alpha);
}

// Text in a window, by what it means.
inline const ImVec4 Text     = FromHex(0x8CF0A4); // ordinary text and numbers
inline const ImVec4 Dim      = FromHex(0x5FA877); // names beside numbers, hints, what is off
inline const ImVec4 Good     = FromHex(0xC6FF4A); // something went right
inline const ImVec4 Warning  = FromHex(0xFFB52E); // look at this; also the paused game
inline const ImVec4 Error    = FromHex(0xFF5B4D); // something failed
inline const ImVec4 Critical = FromHex(0xFF6BE6); // the process cannot go on as it was

// Focus, selection, and what is open or running.
inline const ImVec4 Live     = FromHex(0x45DDF5);
inline const ImVec4 LiveFill = FromHex(0x0F4653); // behind a selected row

// The dark surfaces text stands on, set into the metal. ImGui stores a channel as a
// linear byte, so dark values are far apart: 00, 0D, 16, 1C, 22, 26, 2A, 2D and 31 in
// this hex are the bytes 0 to 8. Anything between is drawn as its nearest one.
inline const ImVec4 Glass       = FromHex(0x000D0D); // the inside of a window
inline const ImVec4 Well        = FromHex(0x0D1616); // a field, a plot, a tick box
inline const ImVec4 WellHovered = FromHex(0x1C2A2A);
inline const ImVec4 WellPressed = LiveFill;

// The metal around them: frames, title strips, the toolbar and buttons.
inline const ImVec4 Metal         = FromHex(0x2A3035);
inline const ImVec4 MetalFocused  = FromHex(0x384249); // the focused window's title strip
inline const ImVec4 MetalHovered  = FromHex(0x4A555D);
inline const ImVec4 MetalPressed  = FromHex(0x1A1E21);
inline const ImVec4 LightEdge     = FromHex(0x77848D); // the edges that face the light, above and left
inline const ImVec4 DarkEdge      = FromHex(0x000000); // the edges in shadow, below and right
inline const ImVec4 Engraving     = FromHex(0xE4EDF2); // lettering on metal
inline const ImVec4 EngravingDim  = FromHex(0x8E9BA3);

[[nodiscard]] inline const ImVec4& OfLogLevel(LogLevel level)
{
	switch (level)
	{
	case LogLevel::Debug:    return Dim;
	case LogLevel::Info:     return Text;
	case LogLevel::Warning:  return Warning;
	case LogLevel::Error:    return Error;
	case LogLevel::Critical: return Critical;
	}
	return Text;
}
}
