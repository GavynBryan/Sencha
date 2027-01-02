#!/usr/bin/env bash
#
# Fitness function: UI colors come from a palette, not scattered literals, so a
# theme can be retuned in one place.
#
# The editor's palette is EditorUiStyle. Forbids, in every editor tree that draws
# UI: raw IM_COL32(...) draw-list colors, and PushStyleColor calls with an inline
# ImVec4(...) literal. (10-editor-ui-look-and-feel.md.)
#
# The debug overlay's palette is debug/DebugOverlayColors.h. Forbids, in the rest of
# engine/*/debug and in CubeDemo's panel, any ImVec4, ImColor or IM_COL32 literal.
#
# Usage: check_ui_colors.sh <source-root>

set -uo pipefail

ROOT="${1:-.}"
UI_DIRS=("$ROOT/editor/common/src/ui" "$ROOT/editor/level_editor/src/ui" "$ROOT/editor/level_editor/src/document/tools"
         "$ROOT/editor/level_editor/src/authoring" "$ROOT/editor/material_editor/src" "$ROOT/editor/project_browser/src"
         "$ROOT/editor/data_editor/src" "$ROOT/editor/decision_editor/src")
status=0

# Greps UI sources for a pattern, excluding EditorUiStyle.* and comment-only lines.
scan() {
    grep -rnE "$1" "${UI_DIRS[@]}" 2>/dev/null \
        | grep -vE '/EditorUiStyle\.(h|cpp):' \
        | grep -vE ':[0-9]+:[[:space:]]*(//|\*|/\*)'
}

raw_col32="$(scan 'IM_COL32[[:space:]]*\(')"
if [ -n "$raw_col32" ]; then
    echo "VIOLATION: raw IM_COL32 color literal in editor/ui (use ImGui::GetColorU32(EditorUi::...))"
    echo "$raw_col32"
    echo
    status=1
fi

inline_style="$(scan 'PushStyleColor[A-Za-z]*\([^;]*ImVec4[[:space:]]*\(')"
if [ -n "$inline_style" ]; then
    echo "VIOLATION: PushStyleColor with an inline ImVec4 color literal in editor/ui (use an EditorUi:: palette color)"
    echo "$inline_style"
    echo
    status=1
fi

OVERLAY_DIRS=("$ROOT/engine/include/debug" "$ROOT/engine/src/debug" "$ROOT/example/CubeDemo")
overlay_literals="$(grep -rnE '(IM_COL32|ImColor|ImVec4([[:space:]]+[A-Za-z_]+[[:space:]]*=?)?)[[:space:]]*([({])' \
                        "${OVERLAY_DIRS[@]}" 2>/dev/null \
    | grep -vE '/DebugOverlayColors\.h:' \
    | grep -vE ':[0-9]+:[[:space:]]*(//|\*|/\*)')"
if [ -n "$overlay_literals" ]; then
    echo "VIOLATION: color literal in the debug overlay (use a DebugColors:: color)"
    echo "$overlay_literals"
    echo
    status=1
fi

if [ "$status" -eq 0 ]; then
    echo "UI color discipline: OK"
fi
exit "$status"
