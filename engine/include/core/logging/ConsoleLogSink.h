#pragma once

#include <core/logging/ILogSink.h>

#include <iosfwd>

// Writes Error and above to one stream and the rest to another, flushing each
// line: a dedicated host's redirected output is its only status surface.
class ConsoleLogSink final : public ILogSink
{
public:
	// Standard output, and standard error for errors.
	ConsoleLogSink();
	ConsoleLogSink(std::ostream& lines, std::ostream& errors);

	void Write(const LogRecord& record) override;

private:
	std::ostream& Lines;
	std::ostream& Errors;
};
