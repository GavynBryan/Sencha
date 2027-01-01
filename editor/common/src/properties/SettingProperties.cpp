#include "properties/SettingProperties.h"

#include <core/text/JoinText.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

PropertyNode GroupProperty(std::string key, std::string label, std::vector<PropertyNode> children)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::Group;
    node.Descriptor.Label = std::move(label);
    node.Children = std::move(children);
    return node;
}

PropertyNode TextProperty(std::string key, std::string label, std::string value, std::string tooltip)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::Text;
    node.Descriptor.Label = std::move(label);
    node.Descriptor.Tooltip = std::move(tooltip);
    node.Value = std::move(value);
    return node;
}

PropertyNode NoteProperty(std::string key, std::string label, std::string text)
{
    PropertyNode node = TextProperty(std::move(key), std::move(label), std::move(text));
    node.Descriptor.ReadOnly = true;
    return node;
}

PropertyNode ChoiceProperty(std::string key, std::string label, std::span<const std::string_view> options,
                            std::size_t current, std::string tooltip)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::Choice;
    node.Descriptor.Label = std::move(label);
    node.Descriptor.Tooltip = std::move(tooltip);
    for (const std::string_view option : options)
        node.Descriptor.Choices.emplace_back(option);
    node.Value = current < options.size() ? std::string(options[current]) : std::string{};
    return node;
}

PropertyNode OpenChoiceProperty(std::string key, std::string label, std::vector<std::string_view> options,
                                std::string_view current, std::string tooltip)
{
    auto found = std::ranges::find(options, current);
    if (found == options.end())
        found = options.insert(options.end(), current);
    const auto index = static_cast<std::size_t>(found - options.begin());
    return ChoiceProperty(std::move(key), std::move(label), options, index, std::move(tooltip));
}

PropertyNode NumberProperty(std::string key, std::string label, double value, double min, double max, double step,
                            std::string tooltip)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::Number;
    node.Descriptor.Label = std::move(label);
    node.Descriptor.Tooltip = std::move(tooltip);
    node.Descriptor.Min = min;
    node.Descriptor.Max = max;
    node.Descriptor.Step = step;
    node.Value = std::format("{}", value);
    return node;
}

PropertyNode ToggleProperty(std::string key, std::string label, bool on, std::string tooltip)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::Toggle;
    node.Descriptor.Label = std::move(label);
    node.Descriptor.Tooltip = std::move(tooltip);
    node.Value = on ? "true" : "false";
    return node;
}

PropertyNode VectorProperty(std::string key, std::string label, std::span<const double> values, std::string tooltip)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::Vector;
    node.Descriptor.Label = std::move(label);
    node.Descriptor.Tooltip = std::move(tooltip);
    std::vector<std::string> parts;
    for (const double value : values)
        parts.push_back(NumberText(value));
    node.Value = JoinText(parts, ", ");
    return node;
}

PropertyNode VectorProperty(std::string key, std::string label, const Vec3d& value, std::string tooltip)
{
    const std::array<double, 3> parts{ value.X, value.Y, value.Z };
    return VectorProperty(std::move(key), std::move(label), parts, std::move(tooltip));
}

void LeadTooltip(PropertyNode& property, std::string_view first)
{
    std::string& tooltip = property.Descriptor.Tooltip;
    if (!first.empty())
        tooltip = tooltip.empty() ? std::string(first) : std::format("{} — {}", first, tooltip);
}

std::optional<std::size_t> ParseChoice(std::string_view value, std::span<const std::string_view> options)
{
    const auto it = std::ranges::find(options, value);
    if (it == options.end())
        return std::nullopt;
    return static_cast<std::size_t>(it - options.begin());
}

std::optional<Vec3d> ParseVec3(std::string_view value)
{
    const std::optional<std::vector<double>> parts = ParseVector(value, 3);
    if (!parts)
        return std::nullopt;
    const Vec3d vector(static_cast<float>((*parts)[0]), static_cast<float>((*parts)[1]), static_cast<float>((*parts)[2]));
    const bool finite = std::isfinite(vector.X) && std::isfinite(vector.Y) && std::isfinite(vector.Z);
    return finite ? std::optional(vector) : std::nullopt;
}

std::string NumberText(double value)
{
    return std::format("{:.6g}", value);
}
