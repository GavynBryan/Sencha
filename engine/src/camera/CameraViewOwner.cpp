#include <camera/CameraViewOwner.h>

#include <camera/CameraSubject.h>
#include <ecs/World.h>

EntityId CameraViewSubject(const World& world, EntityId camera)
{
    const CameraSubject* subject = world.IsRegistered<CameraSubject>() ? world.TryGet<CameraSubject>(camera) : nullptr;
    return subject != nullptr && subject->Subject.IsValid() ? subject->Subject : camera;
}

bool CameraViewIsOwnedBy(const World& world, EntityId camera, EntityId subject)
{
    return !subject.IsValid() || subject == camera || subject == CameraViewSubject(world, camera);
}
