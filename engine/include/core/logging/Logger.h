#pragma once

#include <core/logging/LogLevel.h>

#include <format>
#include <string>
#include <string_view>

class LoggingProvider;

// A named handle to a LoggingProvider, which owns it. Safe from any thread.
class Logger
{
public:
	Logger(LoggingProvider& provider, std::string category);

	Logger(const Logger&) = delete;
	Logger& operator=(const Logger&) = delete;

	[[nodiscard]] bool IsEnabled(LogLevel level) const;
	[[nodiscard]] const std::string& GetCategory() const { return Category; }

	void Log(LogLevel level, std::string_view message) const;
	// Written whatever the level, for what an operator typed and was told.
	void Record(LogLevel level, std::string_view message) const;

	void Debug(std::string_view message)    const { Log(LogLevel::Debug, message); }
	void Info(std::string_view message)     const { Log(LogLevel::Info, message); }
	void Warn(std::string_view message)     const { Log(LogLevel::Warning, message); }
	void Error(std::string_view message)    const { Log(LogLevel::Error, message); }
	void Critical(std::string_view message) const { Log(LogLevel::Critical, message); }

	template <typename... Args>
	void Debug(std::format_string<Args...> format, Args&&... args) const
	{
		LogFormatted(LogLevel::Debug, format.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void Info(std::format_string<Args...> format, Args&&... args) const
	{
		LogFormatted(LogLevel::Info, format.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void Warn(std::format_string<Args...> format, Args&&... args) const
	{
		LogFormatted(LogLevel::Warning, format.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void Error(std::format_string<Args...> format, Args&&... args) const
	{
		LogFormatted(LogLevel::Error, format.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void Critical(std::format_string<Args...> format, Args&&... args) const
	{
		LogFormatted(LogLevel::Critical, format.get(), std::make_format_args(args...));
	}

private:
	void LogFormatted(LogLevel level, std::string_view format, std::format_args args) const;

	LoggingProvider& Provider;
	std::string Category;
};
