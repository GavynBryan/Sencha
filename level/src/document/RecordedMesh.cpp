#include "RecordedMesh.h"

#include <assets/static_mesh/MeshLoader.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRecord.h>

#include <cstddef>
#include <vector>

bool ReadRecordedMesh(const AssetRecord* record, MeshGeometry& out, std::string& error)
{
    if (record == nullptr)
    {
        error = "no asset goes by that path";
        return false;
    }
    std::vector<std::byte> bytes;
    return ReadAssetBytes(*record, bytes, error) && LoadMeshFromBytes(bytes, out, &error);
}
