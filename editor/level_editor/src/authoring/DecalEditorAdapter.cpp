#include "DecalEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/EntityValueTransaction.h"
#include "document/DecalAuthoring.h"
#include "document/DecalPlacement.h"
#include "document/EditorDocument.h"
#include "editmodes/AffordanceHandleMath.h"
#include "render/LineShapes.h"

#include <algorithm>
#include <utility>

namespace
{
struct DecalExtent
{
    Vec2d Size;
    float Depth = 0.0f;
    Transform3f Local;
    Transform3f Parent; // where Local is within; no drag changes it

    bool operator==(const DecalExtent&) const = default;
};

// The box in the decal's own frame, before its scale.
Aabb3d BoxOf(const DecalExtent& extent)
{
    return Aabb3d::FromCenterHalfExtent(Vec3d::Zero(), Vec3d(extent.Size.X, extent.Size.Y, extent.Depth) * 0.5f);
}

// `box` has one face dragged. An edge of the picture moves alone; the two faces of the depth stay as far from the wall.
// The centre is moved in the world, since the handles are there and an uneven parent scale would put it elsewhere.
DecalExtent ExtentFromBox(const DecalExtent& before, const Aabb3d& box)
{
    const Aabb3d was = BoxOf(before);
    const float halfDepth = box.Max.Z != was.Max.Z ? box.Max.Z : -box.Min.Z;
    const Vec3d centre = box.Center();
    DecalExtent after = before;
    after.Size = Vec2d(box.Max.X - box.Min.X, box.Max.Y - box.Min.Y);
    after.Depth = std::max(2.0f * halfDepth, static_cast<float>(AffordanceHandleMath::MinimumThickness));
    const Transform3f toWorld = before.Parent * before.Local;
    after.Local.Position = before.Parent.InverseTransformPoint(toWorld.TransformPoint(Vec3d(centre.X, centre.Y, 0.0f)));
    return after;
}

void WriteExtent(EditorScene& scene, EntityId entity, const DecalExtent& extent)
{
    if (Decal* decal = scene.GetRegistry().Components.TryGet<Decal>(entity))
    {
        decal->Size = extent.Size;
        decal->Depth = extent.Depth;
    }
    scene.SetTransform(entity, extent.Local);
}

class DecalEditorAdapter final : public IEditorComponentAdapter
{
public:
    [[nodiscard]] ComponentTypeId Type() const override { return ResolveComponentTypeId<Decal>(); }

    bool AuthorsViewportAffordances() const override { return true; }

    void BuildViewport(const EditorComponentContext& context, ViewportAffordanceOutput& output) const override
    {
        const Decal* decal = std::as_const(context.Scene.GetRegistry()).Components.TryGetIfRegistered<Decal>(context.Entity);
        const Transform3f* local = context.Scene.TryGetLocalTransform(context.Entity);
        if (!context.Selected || decal == nullptr || local == nullptr)
            return;
        const DecalBox box = DecalBoxOf(*decal, context.Transform);
        AppendBoxEdges(output.Lines, box.Center, box.Rotation, box.Size * 0.5f, EditorTheme::Selection,
                       EditorTheme::OverlayLinePixels);

        const Transform3f* parent = context.Scene.TryGetWorldTransform(context.Scene.GetParent(context.Entity));
        const DecalExtent before{ decal->Size, decal->Depth, *local, parent != nullptr ? *parent : Transform3f{} };
        output.Aabbs.push_back(AabbEditTarget{
            .LocalToWorld = context.Transform,
            .Value = BoxOf(before),
            .BeginEdit = [context, before] {
                return std::make_unique<EntityValueTransaction<Aabb3d, DecalExtent>>(context, before, ExtentFromBox,
                                                                                    WriteExtent);
            },
        });
    }

    // One added by hand lies over those it overlaps, as a placed one does.
    void PrepareAdded(const EditorComponentInspectorContext& context, std::span<std::byte> added) const override
    {
        const MaterialHandle notChosenYet;
        const Transform3f* toWorld = context.Scene.TryGetWorldTransform(context.Entity);
        if (toWorld == nullptr)
            return;
        EditAddedAs<Decal>(added, [&](Decal& decal) {
            decal = NewDecalAt(context.Document, context.Scene.GetParent(context.Entity), notChosenYet, *toWorld,
                               VisibleDecalsOf(context.Document));
        });
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeDecalEditorAdapter()
{
    return std::make_unique<DecalEditorAdapter>();
}
