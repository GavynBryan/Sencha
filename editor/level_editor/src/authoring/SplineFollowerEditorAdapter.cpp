#include "authoring/SplineFollowerEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/EntityReferences.h"
#include "authoring/WorldConnectionRows.h"
#include "document/EditorScene.h"
#include "document/WorldDocument.h"

#include <ecs/World.h>
#include <math/geometry/3d/CubicSpline.h>
#include <spline/Spline.h>
#include <spline/SplineFollower.h>

#include <optional>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kSpline = "spline";
constexpr float kStartMark = 0.15f; // metres

class SplineFollowerEditorAdapter final : public IEditorComponentAdapter
{
public:
    ComponentTypeId Type() const override { return ResolveComponentTypeId<SplineFollower>(); }

    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const World& world = context.Scene.GetRegistry().Components;
        const SplineFollower* follower = world.TryGet<SplineFollower>(context.Entity);
        if (!context.Selected || follower == nullptr)
            return;
        const EntityId spline = context.Scene.EntityWithPersistentId(follower->Spline.Target);
        const CubicSpline* curve = SplineCurveOf(world, spline);
        const Transform3f* toWorld = context.Scene.TryGetWorldTransform(spline);
        if (curve == nullptr || toWorld == nullptr)
            return;
        const Vec3d start = toWorld->TransformPoint(curve->At(follower->Distance).Position);
        AppendLine(output, context.Transform.Position, start, EditorTheme::Selection, 1.0f);
        for (const Vec3d& axis : { Vec3d::Right(), Vec3d::Up(), Vec3d::Forward() })
            AppendLine(output, start - axis * kStartMark, start + axis * kStartMark, EditorTheme::Selection, 2.0f);
    }

    bool AuthorsInspectorRows() const override { return true; }
    bool InspectorRowsFollowFields() const override { return true; }

    std::vector<PropertyNode> InspectorNodes(const EditorComponentInspectorContext& context) const override
    {
        std::vector<PropertyNode> nodes;
        AppendValidationNotes(nodes, context.World.ValidationRecords(), ContentRiskSourceKind::Entity,
                              context.Scene.PersistentIdOf(context.Entity).Value, "It follows its spline");
        return nodes;
    }

    std::optional<EntityReferenceFilter> ReferenceFilter(const EditorComponentInspectorContext&,
                                                         std::string_view key) const override
    {
        if (key != kSpline)
            return std::nullopt;
        return EntityReferenceFilter{ .Admits = [](const EntityReferenceSubject& subject) {
            return subject.Components.TryGetIfRegistered<Spline>(subject.Entity) != nullptr;
        } };
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeSplineFollowerEditorAdapter()
{
    return std::make_unique<SplineFollowerEditorAdapter>();
}
