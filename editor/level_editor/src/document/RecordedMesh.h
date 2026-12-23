#pragma once

#include <assets/static_mesh/MeshGeometry.h>

#include <string>

struct AssetRecord;

// The mesh a record stands for. An imported mesh is named by its source, and only its record
// knows the file it was cooked to. False when it cannot be read, or `record` is null.
[[nodiscard]] bool ReadRecordedMesh(const AssetRecord* record, MeshGeometry& out, std::string& error);
