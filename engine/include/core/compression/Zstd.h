#pragma once

#include <cstddef>
#include <span>
#include <vector>

// One zstd frame. The same bytes at the same level compress to the same frame, for as
// long as the library stays at its pinned version. Empty when it could not be made.
[[nodiscard]] std::vector<std::byte> ZstdCompress(std::span<const std::byte> raw, int level);

// True only when `stored` is a whole frame that fills `raw` exactly; it never writes past it.
[[nodiscard]] bool ZstdDecompress(std::span<const std::byte> stored, std::span<std::byte> raw);
