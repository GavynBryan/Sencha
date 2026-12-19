#pragma once

#include <imgui.h>

#include <cstdint>

// A table of named values for a debug panel: the name dim on the left, the value
// against the right edge of its column, so that digits line up from row to row and do
// not move as they change. Goes between ImGui::Begin and End like any widget.

// A row holds `pairsPerRow` names, each with its value. If it returns false there is
// nothing to draw, and EndNamedValueTable must not be called.
[[nodiscard]] bool BeginNamedValueTable(const char* id, int pairsPerRow);
void EndNamedValueTable();

void DrawNamedValue(const char* name, const char* format, ...) IM_FMTARGS(2);
// A count that should be zero: dim while it is, and in the error colour when it is not.
void DrawFailureCount(const char* name, std::uint64_t count);
