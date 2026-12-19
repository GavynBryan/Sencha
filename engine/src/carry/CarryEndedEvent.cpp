#include <carry/CarryEndedEvent.h>

#include <authored/AuthoredValueTraits.h>
#include <core/metadata/DataSchema.h>

#include <utility>

void AuthoredApiDefinition<CarryEnded>::Encode(const CarryEnded& event, AuthoredArguments& payload)
{
    payload.Resize(3);
    payload.Set(0, AuthoredValue::Entity(event.Carrier));
    payload.Set(1, AuthoredValue::Entity(event.Body));
    payload.Set(2, AuthoredValueTraits<CarryEnd>::Encode(event.Reason));
}

void DeclareCarryEndedEvent(AuthoredEventRegistrationScope& events)
{
    AuthoredEventDefinition ended;
    ended.Name = std::string(kCarryEndedEvent);
    ended.DisplayName = "Carry ended";
    ended.Description = "This was carried, or was carrying, and the body was let go without being dropped.";
    ended.Category = "Physics";
    ended.Payload.Children.push_back(
        MakeDataField(DataFieldKind::Entity, "carrier", "Carrier", "Who carried it; none when they are gone."));
    ended.Payload.Children.push_back(
        MakeDataField(DataFieldKind::Entity, "body", "Body", "What was carried; none when it is gone."));
    DataFieldSchema reason = MakeDataField(DataFieldKind::Enum, "reason", "Reason", "Why it ended.");
    AuthoredValueTraits<CarryEnd>::Describe(reason);
    ended.Payload.Children.push_back(std::move(reason));
    (void)events.Declare(std::move(ended));
}
