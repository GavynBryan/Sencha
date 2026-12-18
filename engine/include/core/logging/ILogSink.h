#pragma once

#include <core/logging/LogRecord.h>

// Where logged messages go. The provider that owns a sink calls Write from any
// thread but never from two at once; a sink must not log from inside it.
class ILogSink
{
public:
	virtual ~ILogSink() = default;

	virtual void Write(const LogRecord& record) = 0;
};
