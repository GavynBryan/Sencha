#include <core/logging/ConsoleLogSink.h>

#include <core/logging/LogText.h>

#include <iostream>

ConsoleLogSink::ConsoleLogSink()
	: ConsoleLogSink(std::cout, std::cerr)
{
}

ConsoleLogSink::ConsoleLogSink(std::ostream& lines, std::ostream& errors)
	: Lines(lines)
	, Errors(errors)
{
}

void ConsoleLogSink::Write(const LogRecord& record)
{
	std::ostream& out = record.Level >= LogLevel::Error ? Errors : Lines;
	out << FormatLogLine(record) << std::flush;
}
