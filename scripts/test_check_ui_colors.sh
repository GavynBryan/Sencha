#!/usr/bin/env bash
#
# Proves that check_ui_colors.sh fails on each way of writing a color into the debug
# overlay, and passes the same code with a palette color.
#
# Usage: test_check_ui_colors.sh <source-root>

set -uo pipefail

CHECK="$1/scripts/check_ui_colors.sh"
TREE="$(mktemp -d)"
trap 'rm -rf "$TREE"' EXIT
mkdir -p "$TREE/engine/src/debug"
status=0

# expect <pass|fail> <line of C++>
expect() {
    echo "$2" > "$TREE/engine/src/debug/SomePanel.cpp"
    local result=fail
    bash "$CHECK" "$TREE" > /dev/null && result=pass
    if [ "$result" != "$1" ]; then
        echo "expected a $1, got a $result: $2"
        status=1
    fi
}

expect fail 'ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "failed");'
expect fail 'constexpr std::array kColors{ ImVec4{ 1.0f, 0.4f, 0.4f, 1.0f } };'
expect fail 'const ImVec4 red = { 1.0f, 0.4f, 0.4f, 1.0f };'
expect fail 'const ImVec4 red{ 1.0f, 0.4f, 0.4f, 1.0f };'
expect fail 'draw->AddLine(a, b, IM_COL32(255, 0, 0, 255));'
expect fail 'draw->AddLine(a, b, ImColor(255, 0, 0));'
expect pass 'ImGui::TextColored(DebugColors::Error, "failed");'
expect pass 'void DrawBar(const ImVec4& color);'

[ "$status" -eq 0 ] && echo "check_ui_colors.sh catches color literals: OK"
exit "$status"
