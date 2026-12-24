#include "MaterialDrop.h"

#include "BrushManipulationSink.h"
#include "EditorWorkspace.h"
#include "document/DecalAuthoring.h"
#include "document/interactions/PlacementAiming.h"
#include "document/placement/PlacementCommand.h"
#include "meshedit/FaceMaterialEdits.h"

#include <algorithm>

namespace
{
bool PlaceDecalUnder(ToolContext& context, const EditorViewport& viewport, Vec2d point, const AssetRef& material)
{
    const PlacementSubject decal{ .What = PlacementSubject::Kind::Entity,
                                  .Key = std::string(ComponentDefinition<Decal>::Identity),
                                  .HeldAssetPath = material.Path };
    return AimPlacementAt(context, viewport, point, decal, 0.0f, PlacementStance::OutFromSurface)
        && PlacePending(context.Placement, context.Document, context.Selection, context.Commands).has_value();
}

bool PaintFaceUnder(EditorWorkspace& workspace, const EditorViewport& viewport, Vec2d point, const AssetRef& material)
{
    const SelectableRef face = workspace.Picking.Pick(viewport, point, workspace.ActiveDocument().GetScene(),
                                                      BrushPickRequest{ .Mode = BrushPickMode::FaceOnly });
    if (!face.IsFace())
        return false;
    BrushManipulationSink& sink = *workspace.Interaction.Sink;
    const std::span<const SelectableRef> selected = workspace.Selection.GetSelection();
    if (std::ranges::find(selected, face) != selected.end())
        ApplyMaterialToSelectedFaces(sink, workspace.Selection, workspace.Commands, material);
    else
        ApplyMaterialToFaces(sink, { &face, 1 }, workspace.Commands, material);
    return true;
}
} // namespace

bool DropMaterial(EditorWorkspace& workspace, const EditorViewport& viewport, Vec2d point, const AssetRef& material)
{
    if (workspace.Interaction.Sink == nullptr)
        return false;
    const bool isDecal = WhyNotADecal(material.Path, EntityId{}, workspace.ActiveDocument()).empty();
    const bool landed = isDecal ? PlaceDecalUnder(*workspace.Interaction.Context, viewport, point, material)
                                : PaintFaceUnder(workspace, viewport, point, material);
    if (landed)
        workspace.Resources.SetActive(material);
    return landed;
}
