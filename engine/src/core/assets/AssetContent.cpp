#include <core/assets/AssetContent.h>

#include <core/assets/AssetRegistry.h>

bool ReadAssetBytes(const AssetRecord& record, std::vector<std::byte>& out)
{
    return record.Content != nullptr && record.Content->Read(out);
}
