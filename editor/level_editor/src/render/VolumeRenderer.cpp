#include "VolumeRenderer.h"

#include "BrushDrawSet.h"
#include "EditorInstancedFillPipeline.h"
#include "EditorInstancedLinePipeline.h"
#include "EditorTheme.h"
#include "document/DocumentSerialization.h"
#include "document/EditorScene.h"

#include <world/registry/Registry.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <optional>
#include <span>
#include <unordered_map>

namespace
{
struct VolumeTint
{
    const IComponentSerializer* Serializer = nullptr;
    Vec4 Fill;
    Vec4 Edge;
};


void CollectVolumeTints(std::vector<VolumeTint>& out)
{
    out.clear();
    for (const auto& serializer : EditorSceneSerializers().Entries())
    {
        const std::optional<EditorVisual> visual = serializer->GetEditorVisual();
        if (visual && visual->VisualKind == EditorVisual::Kind::VolumeTint)
            out.push_back({ serializer.get(), EditorTheme::DeclaredColour(visual->Fill), EditorTheme::DeclaredColour(visual->Edge) });
    }
}
// The problem colour of every cutter a failed cut holds to account. An error
// outranks a warning.
std::unordered_map<EntityId, Vec4, EntityIdHash> CutterProblemEdges(const EditorScene& scene)
{
    std::unordered_map<EntityId, Vec4, EntityIdHash> edges;
    scene.Cuts().ForEachProblem([&](EntityId, const BrushCutReport& report) {
        const bool error = BrushCutReportIsError(report);
        for (EntityId cutter : BrushCutReportCulprits(report))
        {
            Vec4& edge = edges.try_emplace(cutter, EditorTheme::ProblemWarning).first->second;
            if (error)
                edge = EditorTheme::ProblemError;
        }
    });
    return edges;
}
} // namespace

VolumeRenderer::VolumeRenderer(EditorInstancedFillPipeline& fill, EditorInstancedLinePipeline& lines)
    : Fill(fill)
    , Lines(lines)
{
}

void VolumeRenderer::DrawViewport(const FrameContext& frame, const EditorViewport& viewport,
                                  const CameraRenderData& camera, const BrushDrawSet& draws,
                                  const EditorScene* scene, bool showCutters)
{
    std::vector<VolumeTint> tints;
    std::unordered_map<EntityId, Vec4, EntityIdHash> problemEdges;
    if (scene != nullptr)
    {
        CollectVolumeTints(tints);
        problemEdges = CutterProblemEdges(*scene);
    }
    for (const BrushDrawEntity& entity : draws.Entities())
    {
        Vec4 fill = EditorTheme::VolumeFill;
        Vec4 outline = EditorTheme::VolumeEdge;
        if (scene != nullptr && scene->IsCutter(entity.Key.Entity))
        {
            if (!showCutters)
                continue;
            fill = EditorTheme::CutterFill;
            const auto problem = problemEdges.find(entity.Key.Entity);
            outline = problem != problemEdges.end() ? problem->second : EditorTheme::CutterEdge;
        }
        else
            for (const VolumeTint& tint : tints)
                if (entity.Key.Role == BrushRole::Volume
                    && tint.Serializer->HasComponent(entity.Key.Entity, scene->GetRegistry()))
                {
                    fill = tint.Fill;
                    outline = tint.Edge;
                    break;
                }
        for (const BrushMeshRun& run : entity.Runs)
        {
            const BrushDrawMesh& mesh = entity.Meshes[run.MeshIndex];
            if (mesh.Role != BrushRole::Volume)
                continue;
            const std::span<const ColoredVertexInstance> placements =
                AsLineInstances(std::span(entity.InstanceRows).subspan(run.FirstPlacement, run.PlacementCount));
            Scratch.clear();
            for (const Vec3d& position : mesh.VolumeFill)
                Scratch.push_back(ColoredVertex{ .Position = position, .Color = fill });
            if (!Scratch.empty())
                Fill.Submit(frame, viewport, camera, Scratch, placements);
            Scratch.clear();
            for (const BrushEdgeVertex& edge : mesh.Edges)
                Scratch.push_back(ColoredVertex{ .Position = edge.Position, .Color = outline });
            if (!Scratch.empty())
                Lines.Submit(frame, viewport, camera, Scratch, placements);
        }
    }
}
