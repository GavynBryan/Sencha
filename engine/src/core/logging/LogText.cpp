#include <core/logging/LogText.h>

#include <core/text/LocalTimeText.h>

#include <algorithm>
#include <array>
#include <format>

namespace
{
	constexpr std::string_view kContinuation = "\n    ";

	unsigned char ByteAt(std::string_view text, std::size_t index)
	{
		return static_cast<unsigned char>(text[index]);
	}

	// Unicode's table 3-7. The second byte's range is what rules out overlong forms,
	// surrogates and values past U+10FFFF; any later byte is 80 to BF.
	struct Utf8Form
	{
		unsigned char LeadLow, LeadHigh, SecondLow, SecondHigh;
		std::size_t Length;
	};
	constexpr std::array kUtf8Forms{
		Utf8Form{ 0xC2, 0xDF, 0x80, 0xBF, 2 }, Utf8Form{ 0xE0, 0xE0, 0xA0, 0xBF, 3 },
		Utf8Form{ 0xE1, 0xEC, 0x80, 0xBF, 3 }, Utf8Form{ 0xED, 0xED, 0x80, 0x9F, 3 },
		Utf8Form{ 0xEE, 0xEF, 0x80, 0xBF, 3 }, Utf8Form{ 0xF0, 0xF0, 0x90, 0xBF, 4 },
		Utf8Form{ 0xF1, 0xF3, 0x80, 0xBF, 4 }, Utf8Form{ 0xF4, 0xF4, 0x80, 0x8F, 4 },
	};

	bool IsWithin(unsigned char byte, unsigned char low, unsigned char high)
	{
		return byte >= low && byte <= high;
	}

	// Bytes in the well-formed UTF-8 sequence `text` starts with, or 0.
	std::size_t SequenceLength(std::string_view text)
	{
		const unsigned char lead = ByteAt(text, 0);
		if (lead < 0x80)
			return 1;
		const auto form = std::ranges::find_if(kUtf8Forms, [lead](const Utf8Form& candidate) {
			return IsWithin(lead, candidate.LeadLow, candidate.LeadHigh);
		});
		if (form == kUtf8Forms.end() || text.size() < form->Length
		    || !IsWithin(ByteAt(text, 1), form->SecondLow, form->SecondHigh))
			return 0;
		for (std::size_t i = 2; i < form->Length; ++i)
			if (!IsWithin(ByteAt(text, i), 0x80, 0xBF))
				return 0;
		return form->Length;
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
