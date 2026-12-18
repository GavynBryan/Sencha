#pragma once

#include <core/metadata/EnumSchema.h>

#include <array>
#include <optional>
#include <string_view>

enum class LogLevel
{
	Debug,
	Info,
	Warning,
	Error,
	Critical
};

template <>
struct EnumSchema<LogLevel>
{
	static constexpr std::array Values = {
		EnumValue{ LogLevel::Debug, "debug" },
		EnumValue{ LogLevel::Info, "info" },
		EnumValue{ LogLevel::Warning, "warning" },
		EnumValue{ LogLevel::Error, "error" },
		EnumValue{ LogLevel::Critical, "critical" },
	};
};

[[nodiscard]] constexpr std::optional<LogLevel> ParseLogLevel(std::string_view name)
{
	for (const EnumValue<LogLevel>& level : EnumSchema<LogLevel>::Values)
		if (level.Name == name)
			return level.Value;
	return std::nullopt;
}

inline constexpr const char* LevelToString(LogLevel level)
{
	switch (level)
	{
	case LogLevel::Debug:    return "DEBUG";
	case LogLevel::Info:     return "INFO";
	case LogLevel::Warning:  return "WARN";
	case LogLevel::Error:    return "ERROR";
	case LogLevel::Critical: return "CRIT";
	}
	return "???";
}
