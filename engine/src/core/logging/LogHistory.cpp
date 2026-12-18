#include <core/logging/LogHistory.h>

LogHistory::LogHistory(std::size_t capacity)
	: Entries(capacity)
{
}

void LogHistory::Write(const LogRecord& record)
{
	const Entry entry{
		.Time = record.Time,
		.Sequence = record.Sequence,
		.Level = record.Level,
		.Category = std::string(record.Category),
		.Message = std::string(record.Message),
	};
	const std::scoped_lock lock(Mutex);
	Entries.Push(entry);
}

std::vector<LogHistory::Entry> LogHistory::Since(std::uint64_t sequence) const
{
	std::vector<Entry> newer;
	const std::scoped_lock lock(Mutex);
	Entries.ForEach([&](const Entry& entry) {
		if (entry.Sequence > sequence)
			newer.push_back(entry);
	});
	return newer;
}
