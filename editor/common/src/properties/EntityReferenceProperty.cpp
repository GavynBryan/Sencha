#include "properties/EntityReferenceProperty.h"

namespace
{
PropertyVerb ClearVerb()
{
    return { .Id = std::string(EntityReferenceVerbs::Clear), .Label = "Clear" };
}
} // namespace

PropertyNode EntityReferenceProperty(std::string key, std::string label, std::string value, std::string none,
                                     std::string tooltip)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::EntityReference;
    node.Descriptor.Label = std::move(label);
    node.Descriptor.Tooltip = std::move(tooltip);
    if (value.empty())
        node.Reading = std::move(none);
    else
        node.Descriptor.Verbs.push_back(ClearVerb());
    node.Value = std::move(value);
    return node;
}

PropertyNode MixedEntityReferenceProperty(std::string key, std::string label, std::string tooltip)
{
    PropertyNode node = EntityReferenceProperty(std::move(key), std::move(label), {}, {}, std::move(tooltip));
    node.Mixed = true;
    node.Descriptor.Verbs.push_back(ClearVerb());
    return node;
}
