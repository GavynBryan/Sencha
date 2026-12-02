#include <movement/LinkCrossedEvent.h>

#include <core/metadata/DataSchema.h>

#include <string>
#include <utility>

void DeclareLinkCrossedEvent(AuthoredEventRegistrationScope& events)
{
    AuthoredEventDefinition crossed;
    crossed.Name = std::string(kLinkCrossedEvent);
    crossed.DisplayName = "Crossed";
    crossed.Description = "Someone passed through this link, delivered at both of its apertures.";
    crossed.Category = "Links";
    crossed.Payload.Children.push_back(
        MakeDataField(DataFieldKind::Entity, "instigator", "Instigator", "Who passed through."));
    crossed.Instigator = "instigator";
    (void)events.Declare(std::move(crossed));
}
