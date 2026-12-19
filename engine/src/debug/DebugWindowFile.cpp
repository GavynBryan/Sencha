#include <debug/DebugWindowFile.h>

#include <core/console/CVarArchive.h>
#include <core/io/FileBytes.h>
#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <core/logging/Logger.h>
#include <debug/DebugWindowJson.h>

#include <optional>
#include <system_error>
#include <utility>

namespace
{
std::filesystem::path PathBesideSettings(const std::filesystem::path& settingsRoot, std::string_view appName)
{
	if (settingsRoot.empty())
		return {};
	return CVarArchive::FileFor(settingsRoot, appName).replace_filename("debug_windows.json");
}

std::string TextOf(const DebugWindowSet& windows)
{
	return JsonStringify(DebugWindowsToJson(windows), /*pretty*/ true) + '\n';
}
}

DebugWindowFile::DebugWindowFile(const std::filesystem::path& settingsRoot, std::string_view appName, const Logger& log)
	: Path(PathBesideSettings(settingsRoot, appName))
	, Log(log)
{
}

void DebugWindowFile::Load(DebugWindowSet& windows)
{
	std::error_code error;
	const bool exists = !Path.empty() && std::filesystem::exists(Path, error);
	// An error means it could not be told. Reading it then reports why.
	if (exists || error)
		ReadFile(windows);
	TextAtLastLoadOrSave = TextOf(windows);
}

void DebugWindowFile::ReadFile(DebugWindowSet& windows) const
{
	std::string error;
	const std::optional<JsonValue> json = JsonParseFile(Path, &error);
	if (!json.has_value())
		Log.Warn("'{}' could not be read, so debug windows open as they do by default: {}", Path.string(), error);
	else if (!ReadDebugWindowsJson(*json, windows))
		Log.Warn("'{}' has no list of windows, so debug windows open as they do by default", Path.string());
}

bool DebugWindowFile::Save(const DebugWindowSet& windows)
{
	if (Path.empty())
		return false;
	std::string text = TextOf(windows);
	if (text == TextAtLastLoadOrSave)
		return false;
	if (!WriteFileTextMakingFolders(Path, text))
	{
		Log.Warn("debug windows not saved, '{}' could not be written", Path.string());
		return false;
	}
	TextAtLastLoadOrSave = std::move(text);
	return true;
}
