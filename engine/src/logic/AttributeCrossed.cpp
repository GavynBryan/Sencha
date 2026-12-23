#include <logic/AttributeCrossed.h>

#include <attributes/AttributeRegistry.h>
#include <authored/AuthoredEventDispatcher.h>
#include <core/metadata/DataSchema.h>
#include <ecs/World.h>
#include <logic/ResponsesSystem.h>

#include <utility>

void DeclareAttributeCrossedEvent(AuthoredEventRegistrationScope& events)
{
    AuthoredEventDefinition crossed;
    crossed.Name = std::string(kAttributeCrossedEvent);
    crossed.DisplayName = "Attribute crossed";
    crossed.Description = "One of this entity's attributes passed a threshold its declaration names.";
    crossed.Category = "Attributes";
    DataFieldSchema direction = MakeDataField(DataFieldKind::Enum, "direction", "Direction");
    direction.EnumChoices = { { "fell", "Fell", "To the threshold or below it." },
                              { "rose", "Rose", "Above the threshold." } };
    crossed.Payload.Children = {
        MakeDataField(DataFieldKind::String, "attribute", "Attribute", "The attribute's name, e.g. Health."),
        MakeDataField(DataFieldKind::Float, "threshold", "Threshold"),
        MakeDataField(DataFieldKind::Float, "before", "Before", "What it last settled at."),
        MakeDataField(DataFieldKind::Float, "after", "After"),
        std::move(direction),
        MakeDataField(DataFieldKind::Entity, "instigator", "Instigator",
                      "Who applied the effect that moved it this way; none when no effect did."),
    };
    crossed.Instigator = "instigator";
    (void)events.Declare(std::move(crossed));
}

std::optional<AttributeCrossed> ReadAttributeCrossed(const AuthoredEventDelivery& delivery)
{
    const AuthoredArguments* payload = delivery.Payload;
    std::string_view attribute, direction;
    double threshold = 0.0, before = 0.0, after = 0.0;
    AttributeCrossed crossed;
    if (payload == nullptr || !payload->TryGetString(0, attribute) || !payload->TryGetFloat(1, threshold)
        || !payload->TryGetFloat(2, before) || !payload->TryGetFloat(3, after) || !payload->TryGetEnum(4, direction)
        || (direction != "fell" && direction != "rose") || !payload->TryGetEntity(5, crossed.Instigator))
        return std::nullopt;
    crossed.Attribute = attribute;
    crossed.Threshold = static_cast<float>(threshold);
    crossed.Before = static_cast<float>(before);
    crossed.After = static_cast<float>(after);
    crossed.Fell = direction == "fell";
    return crossed;
}

void AnnounceAttributeCrossings(World& world, std::span<const AttributeCrossing> crossings,
                                AuthoredEventDispatcher& events, ResponsesSystem* responses)
{
    const AttributeRegistry* attributes = std::as_const(world).TryGetResource<AttributeRegistry>();
    if (crossings.empty() || attributes == nullptr || !events.Registry().Find(kAttributeCrossedEvent).IsValid())
        return;
    const AttributeCrossing* refused = nullptr;
    for (const AttributeCrossing& crossing : crossings)
    {
        const AttributeCrossed event{ .Attribute = std::string(attributes->GetName(crossing.Attribute)),
                                      .Threshold = crossing.Threshold,
                                      .Before = crossing.Before,
                                      .After = crossing.After,
                                      .Fell = crossing.Fell,
                                      .Instigator = crossing.Instigator };
        if (!events.Publish(crossing.Entity, event))
        {
            // The first refused for an attribute is where it is offered again from.
            if (refused == nullptr || refused->Entity != crossing.Entity || refused->Attribute != crossing.Attribute)
                RetryAttributeCrossing(world, crossing);
            refused = &crossing;
            continue;
        }
        if (responses != nullptr)
            (void)responses->Deliver(crossing.Entity, event);
    }
}
