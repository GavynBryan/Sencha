#include <logic/AttributeCrossed.h>

#include <attributes/AttributeRegistry.h>
#include <authored/AuthoredEventDispatcher.h>
#include <core/metadata/DataSchema.h>
#include <ecs/World.h>
#include <logic/ResponsesSystem.h>

#include <utility>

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
    crossed.Direction = direction == "fell" ? ThresholdDirection::Fell : ThresholdDirection::Rose;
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
                                      .Direction = crossing.Fell ? ThresholdDirection::Fell : ThresholdDirection::Rose,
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
