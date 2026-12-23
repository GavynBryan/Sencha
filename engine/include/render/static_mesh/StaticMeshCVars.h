#pragma once

class ConsoleRegistry;
class StaticMeshCache;

// decals.max_receiver_bytes, which sets SetMaxKeptTriangleBytes on `meshes` while the process runs.
void RegisterStaticMeshCVars(ConsoleRegistry& console, StaticMeshCache& meshes);
