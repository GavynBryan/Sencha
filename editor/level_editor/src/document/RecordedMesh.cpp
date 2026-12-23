#include "RecordedMesh.h"

#include <assets/static_mesh/MeshLoader.h>
#include <core/assets/AssetContent.h>
#include <core/assets/AssetRecord.h>

#include <cstddef>
#include <vector>

bool ReadRecordedMesh(const AssetRecord* record, MeshGeometry& out, std::string& error)
{
    std::vector<std::byte> bytes;
    if (record != nullptr && ReadAssetBytes(*record, bytes))
        return LoadMeshFromBytes(bytes, out, &error);
    error = "its file could not be read";
    return false;
}
