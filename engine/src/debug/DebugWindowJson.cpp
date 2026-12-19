#include <debug/DebugWindowJson.h>

#include <debug/DebugWindowSet.h>

#include <cmath>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
constexpr const char* kWindowsKey = "windows";

// In pixels at debug.ui.scale 1. Far beyond any display, so more is a mistake in the file.
constexpr double kLargestCoordinate = 100'000.0;

JsonValue LayoutToJson(const DebugWindowLayout& layout, const Rect2d& rect)
{
	return JsonValue(JsonValue::Object{
		{ "open", layout.Open },
		{ "pinned", layout.Pinned },
		{ "x", rect.Position.X },
		{ "y", rect.Position.Y },
		{ "width", rect.Size.X },
		{ "height", rect.Size.Y },
	});
}

std::optional<bool> ReadBool(const JsonValue& entry, std::string_view key)
{
	const JsonValue* const value = entry.Find(key);
	if (value == nullptr || !value->IsBool())
		return std::nullopt;
	return value->AsBool();
}

std::optional<float> ReadCoordinate(const JsonValue& entry, std::string_view key)
{
	const JsonValue* const value = entry.Find(key);
	if (value == nullptr || !value->IsNumber() || std::abs(value->AsNumber()) > kLargestCoordinate)
		return std::nullopt;
	return static_cast<float>(value->AsNumber());
}

std::optional<Rect2d> ReadRect(const JsonValue& entry)
{
	const std::optional<float> x = ReadCoordinate(entry, "x");
	const std::optional<float> y = ReadCoordinate(entry, "y");
	const std::optional<float> width = ReadCoordinate(entry, "width");
	const std::optional<float> height = ReadCoordinate(entry, "height");
	if (!x || !y || !width || !height)
		return std::nullopt;
	if (*width <= 0.0f || *height <= 0.0f)
		return std::nullopt;
	return Rect2d(*x, *y, *width, *height);
}

std::optional<DebugWindowLayout> ReadLayout(const JsonValue& entry)
{
	const std::optional<bool> open = ReadBool(entry, "open");
	const std::optional<bool> pinned = ReadBool(entry, "pinned");
	const std::optional<Rect2d> rect = ReadRect(entry);
	if (!open || !pinned || !rect)
		return std::nullopt;
	return DebugWindowLayout{ .Open = *open, .Pinned = *pinned, .Rect = rect };
}
}

JsonValue DebugWindowsToJson(const DebugWindowSet& windows)
{
	JsonValue::Object entries;
	for (const auto& [id, layout] : windows.Layouts())
		if (layout.Rect.has_value())
			entries.emplace_back(id, LayoutToJson(layout, *layout.Rect));
	return JsonValue(JsonValue::Object{ { kWindowsKey, std::move(entries) } });
}

bool ReadDebugWindowsJson(const JsonValue& json, DebugWindowSet& windows)
{
	const JsonValue* const entries = json.Find(kWindowsKey);
	if (entries == nullptr || !entries->IsObject())
		return false;
	for (const auto& [id, entry] : entries->AsObject())
		if (const std::optional<DebugWindowLayout> layout = ReadLayout(entry))
			windows.LayoutOf(id) = *layout;
	return true;
}
