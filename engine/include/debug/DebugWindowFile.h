#pragma once

#include <filesystem>
#include <string>
#include <string_view>

class DebugWindowSet;
class Logger;

// Remembers the debug overlay's windows from one run to the next, in debug_windows.json,
// which is in the same folder as the application's settings.json (CVarArchive).
class DebugWindowFile
{
public:
	// With no `settingsRoot` there is no file: nothing is ever read or written.
	DebugWindowFile(const std::filesystem::path& settingsRoot, std::string_view appName, const Logger& log);

	// Call before the first Save. A window the file does not name stays as it is. A file
	// that cannot be understood changes nothing and is reported once.
	void Load(DebugWindowSet& windows);

	// Writes only what differs from the last Load or Save. True if it wrote.
	bool Save(const DebugWindowSet& windows);

private:
	void ReadFile(DebugWindowSet& windows) const;

	// Empty if there is no file.
	std::filesystem::path Path;
	const Logger& Log;
	// What the windows came to as text when they were last loaded or saved.
	std::string LastText;
};
