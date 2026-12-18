#include "SelectionGlbExport.h"

#include "document/BrushBake.h"
#include "export/GltfMeshExport.h"
#include "workspace/EditorWorkspace.h"

#include <core/logging/Logger.h>
#include <platform/SdlWindow.h>

#include <SDL3/SDL_dialog.h>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace
{
// Self-contained export payload handed to the async save dialog: the callback
// owns it and touches no editor state but the log, which takes any thread.
struct GlbExportPayload
{
    MeshGeometry Geometry;
    std::vector<AssetRef> Materials;
    Logger& Log;
};
}

void ExportSelectionGlb(SdlWindow& window, EditorWorkspace& workspace, Logger& log)
{
    if (window.GetHandle() == nullptr)
        return;

    // The geometry comes from the selection actions (baked in local space
    // through the same kernel as the level cook); the dialog is this layer's.
    const BrushMesh* mesh = workspace.Actions.SelectedExportMesh();
    if (mesh == nullptr)
    {
        log.Warn("export: select a brush or baked brush first");
        return;
    }

    auto payload = std::make_unique<GlbExportPayload>(GlbExportPayload{ .Geometry = {}, .Materials = {}, .Log = log });
    std::string error;
    if (!BakeBrushToGeometry(*mesh, workspace.ActiveDocument().GetDefaultMaterial(),
                             payload->Geometry, payload->Materials, &error))
    {
        log.Error("export: {}", error);
        return;
    }

    static constexpr SDL_DialogFileFilter kGlbFilters[] = { { "Binary glTF", "glb" } };
    SDL_ShowSaveFileDialog(
        [](void* userdata, const char* const* filelist, int)
        {
            std::unique_ptr<GlbExportPayload> owned(static_cast<GlbExportPayload*>(userdata));
            if (filelist == nullptr || filelist[0] == nullptr)
                return;
            std::filesystem::path path(filelist[0]);
            if (path.extension() != ".glb")
                path += ".glb";
            std::string writeError;
            if (!WriteGlbFile(owned->Geometry, owned->Materials, path, &writeError))
                owned->Log.Error("export: {}", writeError);
            else
                owned->Log.Info("exported '{}'", path.string());
        },
        payload.release(),
        window.GetHandle(),
        kGlbFilters,
        static_cast<int>(std::size(kGlbFilters)),
        nullptr);
}
