#pragma once

#include <filesystem>
#include <string>

struct EngineAppConfig;
class DebugWindowSet;
class Logger;

// Remembers the debug overlay's windows from one run to the next, in debug_windows.json,
// which is in the same folder as the application's settings.json (CVarArchive).
class DebugWindowFile
{
public:
	// With no `settingsRoot` there is no file: nothing is ever read or written.
	DebugWindowFile(const std::filesystem::path& settingsRoot, const EngineAppConfig& app, const Logger& log);

	// Call before the first Save, which would otherwise write over the last run's windows.
	// A window the file does not name stays as it is. A file that cannot be read or
	// understood changes nothing and is reported.
	void Load(DebugWindowSet& windows);

	// Writes only what differs from the last Load or Save. True if it wrote.
	bool Save(const DebugWindowSet& windows);

private:
	void ReadFile(DebugWindowSet& windows) const;

	// Empty if there is no file.
	std::filesystem::path Path;
	const Logger& Log;
	// The windows as JSON then. Save has nothing to do while they still come to the same.
	std::string TextAtLastLoadOrSave;
};
