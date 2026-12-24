#include "DecalEditorAdapter.h"

#include "EditorTheme.h"
#include "authoring/AffordanceStrokes.h"
#include "authoring/EntityValueTransaction.h"
#include "document/DecalAuthoring.h"
#include "document/DecalPlacement.h"
#include "document/EditorDocument.h"
#include "editmodes/AffordanceHandleMath.h"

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

// The picture's edges move one at a time. The depth stays centred on the wall, so both its faces follow the one dragged.
// A parent's uneven scale stretches along the world place of a turned decal's edges, so its centre moves there.
DecalExtent ExtentFilling(const DecalExtent& before, const Aabb3d& box)
{
    const Aabb3d was = BoxOf(before);
    const float reach = box.Max.Z != was.Max.Z ? box.Max.Z : -box.Min.Z;
    const Vec3d centre = box.Center();
    DecalExtent after = before;
    after.Size = Vec2d(box.Max.X - box.Min.X, box.Max.Y - box.Min.Y);
    after.Depth = std::max(2.0f * reach, static_cast<float>(AffordanceHandleMath::MinimumThickness));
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
        AppendBox(output, box.Center, box.Rotation, box.Size * 0.5f, EditorTheme::Selection);

        const Transform3f* parent = context.Scene.TryGetWorldTransform(context.Scene.GetParent(context.Entity));
        const DecalExtent before{ decal->Size, decal->Depth, *local, parent != nullptr ? *parent : Transform3f{} };
        output.Aabbs.push_back(AabbEditTarget{
            .LocalToWorld = context.Transform,
            .Value = BoxOf(before),
            .BeginEdit = [context, before] {
                return std::make_unique<EntityValueTransaction<Aabb3d, DecalExtent>>(context, before, ExtentFilling,
                                                                                    WriteExtent);
            },
        });
    }

    // One added by hand lies over those it overlaps, as a placed one does.
    void PrepareAdded(const EditorComponentInspectorContext& context, std::span<std::byte> added) const override
    {
        const Transform3f* toWorld = context.Scene.TryGetWorldTransform(context.Entity);
        if (toWorld == nullptr)
            return;
        EditAddedAs<Decal>(added, [&](Decal& decal) {
            decal = NewDecalAt(context.Document, context.Scene.GetParent(context.Entity), MaterialHandle{}, *toWorld,
                               VisibleDecalsOf(context.Document));
        });
    }
};
} // namespace

std::unique_ptr<IEditorComponentAdapter> MakeDecalEditorAdapter()
{
    return std::make_unique<DecalEditorAdapter>();
}
