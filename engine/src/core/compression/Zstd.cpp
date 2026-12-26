#include <core/compression/Zstd.h>

#include <zstd.h>

std::vector<std::byte> ZstdCompress(std::span<const std::byte> raw, int level)
{
    std::vector<std::byte> stored(ZSTD_compressBound(raw.size()));
    const std::size_t size = ZSTD_compress(stored.data(), stored.size(), raw.data(), raw.size(), level);
    stored.resize(ZSTD_isError(size) != 0 ? 0 : size);
    return stored;
}

bool ZstdDecompress(std::span<const std::byte> stored, std::span<std::byte> raw)
{
    // ZSTD_decompress also takes several frames in a row.
    if (ZSTD_findFrameCompressedSize(stored.data(), stored.size()) != stored.size())
        return false;
    const std::size_t size = ZSTD_decompress(raw.data(), raw.size(), stored.data(), stored.size());
    return ZSTD_isError(size) == 0 && size == raw.size();
}
