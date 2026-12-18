#include <core/logging/Logger.h>

#include <core/logging/LoggingProvider.h>

#include <utility>

Logger::Logger(LoggingProvider& provider, std::string category)
	: Provider(provider)
	, Category(std::move(category))
{
}

bool Logger::IsEnabled(LogLevel level) const
{
	return Provider.IsEnabled(level);
}

void Logger::Log(LogLevel level, std::string_view message) const
{
	if (IsEnabled(level))
		Provider.Dispatch(level, Category, message);
}

void Logger::Record(LogLevel level, std::string_view message) const
{
	Provider.Dispatch(level, Category, message);
}

void Logger::LogFormatted(LogLevel level, std::string_view format, std::format_args args) const
{
	if (IsEnabled(level))
		Provider.Dispatch(level, Category, std::vformat(format, args));
}
