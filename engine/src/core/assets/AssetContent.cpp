#include <core/assets/AssetContent.h>

#include <core/assets/AssetRecord.h>

bool ReadAssetBytes(const AssetRecord& record, std::vector<std::byte>& out, std::string& error)
{
    if (record.Content != nullptr)
        return record.Content->Read(out, error);
    error = "it is not held as bytes";
    return false;
}
