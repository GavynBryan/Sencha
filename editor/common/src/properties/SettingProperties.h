#pragma once

#include "properties/PropertyNode.h"

#include <core/text/ValueText.h>
#include <math/Vec.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Properties for plain settings -- a tool's, a view's: one of several named
// options, a number in a range, a switch. Values travel as text both ways, the
// property model's rule; these write it and read it back.

[[nodiscard]] PropertyNode GroupProperty(std::string key, std::string label, std::vector<PropertyNode> children = {});
[[nodiscard]] PropertyNode TextProperty(std::string key, std::string label, std::string value, std::string tooltip = {});
// A fact shown beside the settings, never edited.
[[nodiscard]] PropertyNode NoteProperty(std::string key, std::string label, std::string text);
[[nodiscard]] PropertyNode ChoiceProperty(std::string key, std::string label, std::span<const std::string_view> options,
                                          std::size_t current, std::string tooltip = {});
// One that still shows a `current` that is no longer among its options.
[[nodiscard]] PropertyNode OpenChoiceProperty(std::string key, std::string label, std::vector<std::string_view> options,
                                              std::string_view current, std::string tooltip = {});
[[nodiscard]] PropertyNode NumberProperty(std::string key, std::string label, double value, double min, double max,
                                          double step, std::string tooltip = {});
[[nodiscard]] PropertyNode ToggleProperty(std::string key, std::string label, bool on, std::string tooltip = {});
// Several numbers edited together, written "x, y".
[[nodiscard]] PropertyNode VectorProperty(std::string key, std::string label, std::span<const double> values,
                                          std::string tooltip = {});
[[nodiscard]] PropertyNode VectorProperty(std::string key, std::string label, const Vec3d& value,
                                          std::string tooltip = {});

// Says `first` before what the property's tooltip says already.
void LeadTooltip(PropertyNode& property, std::string_view first);

[[nodiscard]] std::optional<std::size_t> ParseChoice(std::string_view value, std::span<const std::string_view> options);
// Three finite numbers.
[[nodiscard]] std::optional<Vec3d> ParseVec3(std::string_view value);
// A number as properties write it.
[[nodiscard]] std::string NumberText(double value);
