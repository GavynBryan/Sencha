#pragma once

#include <core/containers/BoundedRing.h>
#include <core/logging/ILogSink.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

// Keeps the newest messages for a frontend to read from its own thread. A full
// history drops its oldest, and the gap in Sequence says how many went.
class LogHistory final : public ILogSink
{
public:
	static constexpr std::size_t kDefaultCapacity = 512;

	struct Entry
	{
		std::chrono::system_clock::time_point Time;
		std::uint64_t Sequence = 0;
		LogLevel Level = LogLevel::Info;
		std::string Category;
		std::string Message;
	};

	explicit LogHistory(std::size_t capacity = kDefaultCapacity);

	void Write(const LogRecord& record) override;

	// Copies of everything kept that is newer than `sequence`, oldest first. 0 reads it all.
	[[nodiscard]] std::vector<Entry> Since(std::uint64_t sequence) const;

private:
	mutable std::mutex Mutex;
	BoundedRing<Entry> Entries;
};
