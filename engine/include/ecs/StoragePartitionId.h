#pragma once

#include <compare>
#include <cstdint>

// Dense runtime storage partition key inside one World; 0 is the persistent partition.
struct StoragePartitionId
{
    std::uint16_t Value = 0;

    [[nodiscard]] static constexpr StoragePartitionId Default()
    {
        return StoragePartitionId{ 0 };
    }

    friend constexpr bool operator==(StoragePartitionId, StoragePartitionId) = default;
    friend constexpr auto operator<=>(StoragePartitionId, StoragePartitionId) = default;
};
