#pragma once

#include <core/handle/Handle.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// A recording kept as Ogg Vorbis, about a tenth of its size as an AudioClip, and decoded as it
// is heard. Docs: docs/audio/music.md.
struct CompressedClip
{
    std::vector<std::byte> Vorbis;
    std::uint32_t SampleRate = 0;
    std::uint8_t ChannelCount = 0;
    std::uint32_t FrameCount = 0;

    [[nodiscard]] bool IsValid() const
    {
        return !Vorbis.empty() && SampleRate > 0 && ChannelCount > 0 && FrameCount > 0;
    }
};

using CompressedClipHandle = Handle<struct CompressedClipHandleTag>;
