#pragma once

#include "commands/ICommand.h"
#include "brush/BrushRecord.h"
#include "brush/FaceMaterial.h"
#include "document/EntityByIdentity.h"

#include <math/geometry/3d/Transform3d.h>

#include <cmath>
#include <memory>
#include <utility>
#include <vector>

// Moves an entity's origin (transform position) to a new world point and shifts
// the brush's local vertices by the inverse, so the geometry stays exactly where
// it was. Everything else placed in the brush's frame shifts with the vertices:
// each face's texture, the modifier stack (a mirror plane is a local-space
// position too) and the entity's children. One undoable step.
class SetBrushOriginCommand : public ICommand
{
public:
    struct Child
    {
        EntityByIdentity Edited;
        Transform3f Before; // local
        Transform3f After;
    };

    SetBrushOriginCommand(EditorScene& scene, EntityId entity,
                          Transform3f beforeTransform, Transform3f afterTransform,
                          BrushRecord before, BrushRecord after, std::vector<Child> children)
        : Scene(scene), Edited(scene, entity)
        , BeforeTransform(beforeTransform), AfterTransform(afterTransform)
        , Before(std::move(before)), After(std::move(after)), Children(std::move(children)) {}

    void Execute() override
    {
        Scene.SetWorldTransform(Edited.Live(), AfterTransform);
        Scene.SetBrushRecord(Edited.Live(), After);
        for (const Child& child : Children)
            Scene.SetTransform(child.Edited.Live(), child.After);
    }

    void Undo() override
    {
        Scene.SetWorldTransform(Edited.Live(), BeforeTransform);
        Scene.SetBrushRecord(Edited.Live(), Before);
        for (const Child& child : Children)
            Scene.SetTransform(child.Edited.Live(), child.Before);
    }

private:
    EditorScene& Scene;
    EntityByIdentity Edited;
    Transform3f BeforeTransform;
    Transform3f AfterTransform;
    BrushRecord Before;
    BrushRecord After;
    std::vector<Child> Children;
};

// Builds the command that re-origins `entity` to `newOrigin` (world). nullptr if
// the entity has no brush/transform, or the origin is already there (no-op).
[[nodiscard]] inline std::unique_ptr<ICommand> MakeSetBrushOriginCommand(EditorScene& scene,
                                                                         EntityId entity,
                                                                         Vec3d newOrigin)
{
    const Transform3f* transform = scene.TryGetWorldTransform(entity);
    const BrushRecord* record = scene.TryGetBrushRecord(entity);
    if (transform == nullptr || record == nullptr)
        return nullptr;

    const Vec3d worldShift = transform->Position - newOrigin;
    if (worldShift.SqrMagnitude() <= 1.0e-10f)
        return nullptr;

    // Keep world positions fixed: newLocal = oldLocal + (R*S)^-1 * (oldOrigin - newOrigin).
    const Vec3d unrotated = transform->Rotation.Conjugate().RotateVector(worldShift);
    const Vec3d localShift(
        transform->Scale.X != 0.0f ? unrotated.X / transform->Scale.X : unrotated.X,
        transform->Scale.Y != 0.0f ? unrotated.Y / transform->Scale.Y : unrotated.Y,
        transform->Scale.Z != 0.0f ? unrotated.Z / transform->Scale.Z : unrotated.Z);

    Transform3f afterTransform = *transform;
    afterTransform.Position = newOrigin;

    BrushRecord after = *record;
    for (BrushVertex& vertex : after.Mesh.Vertices)
        vertex.Position += localShift;
    for (BrushFace& face : after.Mesh.Faces)
        face.Material.Uv = UvProjectionShifted(face.Material.Uv, localShift);
    RebaseBrushModifiers(after.Modifiers, localShift);

    std::vector<SetBrushOriginCommand::Child> children;
    for (EntityId child : scene.ChildrenOf(entity))
        if (const Transform3f* local = scene.TryGetLocalTransform(child))
        {
            children.push_back({ EntityByIdentity(scene, child), *local, *local });
            children.back().After.Position += localShift;
        }

    return std::make_unique<SetBrushOriginCommand>(
        scene, entity, *transform, afterTransform, *record, std::move(after), std::move(children));
}
