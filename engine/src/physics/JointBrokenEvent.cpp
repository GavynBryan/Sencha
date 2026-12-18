#include <physics/JointBrokenEvent.h>

#include <core/metadata/DataSchema.h>

#include <string>
#include <utility>

void DeclareJointBrokenEvent(AuthoredEventRegistrationScope& events)
{
    AuthoredEventDefinition broken;
    broken.Name = std::string(kJointBrokenEvent);
    broken.DisplayName = "Broken";
    broken.Description = "This joint carried more than it can and let go, or a portal parted its ends.";
    broken.Category = "Physics";
    broken.Payload.Children.push_back(
        MakeDataField(DataFieldKind::Entity, "a", "End A", "What it held; none for the world."));
    broken.Payload.Children.push_back(
        MakeDataField(DataFieldKind::Entity, "b", "End B", "What it held; none for the world."));
    (void)events.Declare(std::move(broken));
}
