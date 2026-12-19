#pragma once

#include <core/logging/LoggingProvider.h>

#include <cstdint>
#include <functional>

class LogHistory;

//=============================================================================
// DebugService
//
// Backend state for engine debugging. This service deliberately knows nothing
// about SDL, ImGui, Vulkan, render phases, panels, or game pause policy.
//=============================================================================
class DebugService
{
public:
	// `log` is what debug frontends read the engine's output from; the provider owns it.
	DebugService(LoggingProvider& logging, const LogHistory& log);

	~DebugService();

	DebugService(const DebugService&) = delete;
	DebugService& operator=(const DebugService&) = delete;
	DebugService(DebugService&&) = delete;
	DebugService& operator=(DebugService&&) = delete;

	// -- Toggle ---------------------------------------------------------------

	void Toggle();
	void Open();
	void Close();
	bool IsOpen() const { return Opened; }
	// Changes with every opening, even one that closed again before anybody looked.
	[[nodiscard]] std::uint64_t TimesOpened() const { return Openings; }
	void SetOpenChangedCallback(std::function<void(bool)> callback)
	{
		OnOpenChanged = std::move(callback);
	}

	[[nodiscard]] const LogHistory& GetLogHistory() const { return History; }

private:
	Logger& Log;
	const LogHistory& History;
	std::function<void(bool)> OnOpenChanged;
	bool Opened = false;
	std::uint64_t Openings = 0;
};
