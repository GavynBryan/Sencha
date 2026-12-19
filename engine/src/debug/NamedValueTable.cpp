#include "NamedValueTable.h"

#include <debug/DebugOverlayColors.h>

#include <array>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>

namespace
{
constexpr float kValueColumnLetters = 10.0f;

void DrawName(const char* name)
{
	ImGui::TableNextColumn();
	ImGui::TextColored(DebugColors::Dim, "%s", name);
}

void DrawValue(const char* value, const ImVec4& color)
{
	ImGui::TableNextColumn();
	const float unused = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(value).x;
	if (unused > 0.0f)
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + unused);
	ImGui::TextColored(color, "%s", value);
}
}

bool BeginNamedValueTable(const char* id, int pairsPerRow)
{
	// NoClip keeps the whole table in one draw call.
	constexpr ImGuiTableFlags flags = ImGuiTableFlags_NoClip | ImGuiTableFlags_NoSavedSettings;
	const float letterWidth = ImGui::CalcTextSize("0").x;
	ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, { letterWidth, ImGui::GetStyle().CellPadding.y });
	const bool visible = ImGui::BeginTable(id, pairsPerRow * 2, flags);
	ImGui::PopStyleVar();
	if (!visible)
		return false;
	for (int pair = 0; pair < pairsPerRow; ++pair)
	{
		ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthFixed, letterWidth * kValueColumnLetters);
	}
	return true;
}

void EndNamedValueTable()
{
	ImGui::EndTable();
}

void DrawNamedValue(const char* name, const char* format, ...)
{
	std::array<char, 64> value{};
	va_list arguments;
	va_start(arguments, format);
	std::vsnprintf(value.data(), value.size(), format, arguments);
	va_end(arguments);

	DrawName(name);
	DrawValue(value.data(), DebugColors::Text);
}

void DrawFailureCount(const char* name, std::uint64_t count)
{
	std::array<char, 24> value{};
	std::snprintf(value.data(), value.size(), "%" PRIu64, count);
	DrawName(name);
	DrawValue(value.data(), count == 0 ? DebugColors::Dim : DebugColors::Error);
}
