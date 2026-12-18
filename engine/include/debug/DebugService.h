#pragma once

#include <core/logging/LoggingProvider.h>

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
};
