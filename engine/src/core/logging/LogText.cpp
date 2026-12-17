#include <core/logging/LogText.h>

#include <core/text/LocalTimeText.h>

#include <format>

namespace
{
	constexpr std::string_view kContinuation = "\n    ";

	unsigned char ByteAt(std::string_view text, std::size_t index)
	{
		return static_cast<unsigned char>(text[index]);
	}

	// Bytes in the well-formed UTF-8 sequence `text` starts with, or 0.
	std::size_t SequenceLength(std::string_view text)
	{
		const unsigned char lead = ByteAt(text, 0);
		if (lead < 0x80)
			return 1;
		const std::size_t length = lead >= 0xC2 && lead <= 0xDF ? 2
			: lead >= 0xE0 && lead <= 0xEF                      ? 3
			: lead >= 0xF0 && lead <= 0xF4                      ? 4
			                                                    : 0;
		if (length == 0 || text.size() < length)
			return 0;

		// The second byte's range is what rules out overlong forms, surrogates and values past U+10FFFF.
		const unsigned char low = lead == 0xE0 ? 0xA0 : lead == 0xF0 ? 0x90 : 0x80;
		const unsigned char high = lead == 0xED ? 0x9F : lead == 0xF4 ? 0x8F : 0xBF;
		if (ByteAt(text, 1) < low || ByteAt(text, 1) > high)
			return 0;
		for (std::size_t i = 2; i < length; ++i)
			if ((ByteAt(text, i) & 0xC0) != 0x80)
				return 0;
		return length;
	}

	// U+0000 to U+001F, U+007F, and U+0080 to U+009F, which a terminal obeys as it does ESC.
	bool IsControl(std::string_view sequence)
	{
		const unsigned char lead = ByteAt(sequence, 0);
		if (sequence.size() == 1)
			return lead < 0x20 || lead == 0x7F;
		return lead == 0xC2 && ByteAt(sequence, 1) < 0xA0;
	}

	void AppendSpelledOut(std::string& out, std::string_view bytes)
	{
		for (std::size_t i = 0; i < bytes.size(); ++i)
			out += std::format("\\x{:02x}", ByteAt(bytes, i));
	}
}

std::string EscapeLogText(std::string_view text)
{
	while (text.ends_with('\n') || text.ends_with('\r'))
		text.remove_suffix(1);

	std::string out;
	out.reserve(text.size());
	while (!text.empty())
	{
		const std::size_t length = SequenceLength(text);
		const std::string_view sequence = text.substr(0, length == 0 ? 1 : length);
		if (sequence == "\n")
			out += kContinuation;
		else if (text.starts_with("\r\n"))
			;
		else if (length == 0 || (IsControl(sequence) && sequence != "\t"))
			AppendSpelledOut(out, sequence);
		else
			out += sequence;
		text.remove_prefix(sequence.size());
	}
	return out;
}

std::string FormatLogLine(const LogRecord& record)
{
	const auto sinceEpoch = std::chrono::duration_cast<std::chrono::milliseconds>(record.Time.time_since_epoch());
	return std::format("[{}.{:03}] [{}] {}: {}\n", LocalTimeText(record.Time, "%Y-%m-%d %H:%M:%S"),
	                   sinceEpoch.count() % 1000, LevelToString(record.Level), EscapeLogText(record.Category),
	                   EscapeLogText(record.Message));
}
