#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

// A 16-bit PCM .wav file.
[[nodiscard]] inline std::vector<std::byte> MakeWavBytes(std::uint32_t sampleRate, std::uint16_t channels,
                                                         std::span<const std::int16_t> samples)
{
    const std::uint32_t dataBytes = static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
    const std::uint16_t blockAlign = static_cast<std::uint16_t>(channels * sizeof(std::int16_t));
    const std::uint32_t byteRate = sampleRate * blockAlign;

    std::vector<std::byte> out(44 + dataBytes);
    auto* p = reinterpret_cast<std::uint8_t*>(out.data());
    auto put32 = [&p](std::uint32_t v) { std::memcpy(p, &v, 4); p += 4; };
    auto put16 = [&p](std::uint16_t v) { std::memcpy(p, &v, 2); p += 2; };
    auto putTag = [&p](const char* tag) { std::memcpy(p, tag, 4); p += 4; };

    putTag("RIFF"); put32(36 + dataBytes); putTag("WAVE");
    putTag("fmt "); put32(16);
    put16(1); // PCM
    put16(channels); put32(sampleRate); put32(byteRate);
    put16(blockAlign); put16(16);
    putTag("data"); put32(dataBytes);
    std::memcpy(p, samples.data(), dataBytes);
    return out;
}
