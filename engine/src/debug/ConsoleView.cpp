#include <debug/ConsoleView.h>

#include <core/console/ConsoleCompletion.h>
#include <core/console/ConsoleService.h>
#include <core/console/ConsoleTranscript.h>
#include <core/logging/LogHistory.h>
#include <debug/DebugOverlayColors.h>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace
{
    constexpr std::array kLevelNames{ "Debug", "Info", "Warn", "Error", "Crit" };
    constexpr int kMostSuggestionsShown = 8;
    // With room for fewer, the category filter goes on a line of its own.
    constexpr float kNarrowestCategoryLetters = 12.0f;

    // The filters are the log's; the console's own exchange always shows.
    bool PassesFilters(const ConsoleFeed::Line& line, const ConsoleViewState& state)
    {
        if (line.Category == kConsoleLogCategory)
            return true;
        return state.LevelFilter[static_cast<std::size_t>(line.Level)]
            && line.Category.find(state.CategoryFilter) != std::string::npos;
    }

    // Beside the last item, in the margin left of the text.
    void DrawSeverityBar(const ImVec4& color)
    {
        if (!ImGui::IsItemVisible())
            return;
        const float width = ImGui::GetFontSize() * 0.25f;
        const ImVec2 textMin = ImGui::GetItemRectMin();
        const float left = textMin.x - 2.0f * width;
        ImGui::GetWindowDrawList()->AddRectFilled({ left, textMin.y }, { left + width, ImGui::GetItemRectMax().y },
                                                  ImGui::GetColorU32(color));
    }

    void DrawLine(const ConsoleFeed::Line& line)
    {
        const ImVec4& color = DebugColors::OfLogLevel(line.Level);
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(line.Text.data(), line.Text.data() + line.Text.size());
        ImGui::PopStyleColor();
        if (line.Level >= LogLevel::Warning)
            DrawSeverityBar(color);
    }

    float RoomBehindLastItem()
    {
        const float rightEdge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        return rightEdge - ImGui::GetItemRectMax().x - ImGui::GetStyle().ItemSpacing.x;
    }

    void DrawFilters(ConsoleViewState& state)
    {
        if (ImGui::Button("Clear"))
            state.Feed.Clear();
        for (std::size_t level = 0; level < kLevelNames.size(); ++level)
        {
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, DebugColors::OfLogLevel(static_cast<LogLevel>(level)));
            ImGui::Checkbox(kLevelNames[level], &state.LevelFilter[level]);
            ImGui::PopStyleColor();
        }
        if (RoomBehindLastItem() >= kNarrowestCategoryLetters * ImGui::CalcTextSize("0").x)
            ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##category", "category", state.CategoryFilter, sizeof(state.CategoryFilter));
    }

    // `heightBelow` is left free for the input.
    void DrawOutput(ConsoleViewState& state, float heightBelow)
    {
        ImGui::BeginChild("##console_output", ImVec2(0.0f, -heightBelow), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs);
        const bool stick = state.ScrollToBottom || ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
        state.ScrollToBottom = false;

        state.Feed.ForEach([&](const ConsoleFeed::Line& line) {
            if (PassesFilters(line, state))
                DrawLine(line);
        });

        if (stick)
            ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
    }

    struct InputCallbackData
    {
        ConsoleViewState* State;
        const ConsoleRegistry* Registry;
    };

    // Start index of the token under the cursor (the run after the last space).
    std::size_t LastTokenStart(std::string_view text)
    {
        const std::size_t ws = text.find_last_of(" \t");
        return ws == std::string_view::npos ? 0 : ws + 1;
    }

    void RecomputeSuggestions(ConsoleViewState& state,
                              const ConsoleRegistry& registry,
                              std::string_view line)
    {
        // No popup on a blank line: there, Up/Down recall history instead.
        state.Suggestions = line.empty() ? std::vector<std::string>{}
                                         : SuggestConsoleCompletions(registry, line);
        state.SelectedSuggestion = -1;
    }

    // Buffer-side accept (click path): replace the token under the cursor with the
    // chosen suggestion plus a trailing space, then recompute the next level. The
    // Tab path edits the active widget instead (see AcceptInCallback).
    void AcceptSuggestion(ConsoleViewState& state, const ConsoleRegistry& registry, int index)
    {
        if (index < 0 || index >= static_cast<int>(state.Suggestions.size()))
            return;
        std::string text(state.Input);
        const std::size_t start = LastTokenStart(text);
        text.replace(start, std::string::npos, state.Suggestions[static_cast<std::size_t>(index)]);
        text.push_back(' ');
        std::snprintf(state.Input, sizeof(state.Input), "%s", text.c_str());
        RecomputeSuggestions(state, registry, state.Input);
    }

    // Tab acceptance: replace the current token with the chosen suggestion, in
    // place, so the cursor and focus stay put.
    void AcceptInCallback(ImGuiInputTextCallbackData* data,
                          ConsoleViewState& state,
                          const ConsoleRegistry& registry)
    {
        if (state.Suggestions.empty())
            return;
        const int index = state.SelectedSuggestion >= 0 ? state.SelectedSuggestion : 0;
        if (index >= static_cast<int>(state.Suggestions.size()))
            return;
        const std::string& pick = state.Suggestions[static_cast<std::size_t>(index)];

        const std::string_view current(data->Buf, static_cast<std::size_t>(data->BufTextLen));
        const int start = static_cast<int>(LastTokenStart(current));
        data->DeleteChars(start, data->BufTextLen - start);
        data->InsertChars(start, pick.c_str());
        data->InsertChars(data->CursorPos, " ");

        RecomputeSuggestions(state, registry,
                             std::string_view(data->Buf, static_cast<std::size_t>(data->BufTextLen)));
    }

    int InputTextCallback(ImGuiInputTextCallbackData* data)
    {
        auto* cb = static_cast<InputCallbackData*>(data->UserData);
        ConsoleViewState& state = *cb->State;
        const ConsoleRegistry& registry = *cb->Registry;

        switch (data->EventFlag)
        {
        case ImGuiInputTextFlags_CallbackEdit:
            RecomputeSuggestions(state, registry,
                                 std::string_view(data->Buf, static_cast<std::size_t>(data->BufTextLen)));
            state.History.ResetCursor();
            break;

        case ImGuiInputTextFlags_CallbackCompletion:
            AcceptInCallback(data, state, registry);
            break;

        case ImGuiInputTextFlags_CallbackHistory:
            if (!state.Suggestions.empty())
            {
                // Popup open: arrows move the highlight, wrapping around.
                const int count = static_cast<int>(state.Suggestions.size());
                if (data->EventKey == ImGuiKey_UpArrow)
                    state.SelectedSuggestion =
                        state.SelectedSuggestion <= 0 ? count - 1 : state.SelectedSuggestion - 1;
                else if (data->EventKey == ImGuiKey_DownArrow)
                    state.SelectedSuggestion = (state.SelectedSuggestion + 1) % count;
            }
            else
            {
                // No popup: arrows recall command history into the buffer.
                std::optional<std::string_view> entry;
                if (data->EventKey == ImGuiKey_UpArrow)
                    entry = state.History.Prev();
                else if (data->EventKey == ImGuiKey_DownArrow)
                    entry = state.History.Next();
                data->DeleteChars(0, data->BufTextLen);
                if (entry)
                {
                    const std::string text(*entry);
                    data->InsertChars(0, text.c_str());
                }
            }
            break;

        default:
            break;
        }
        return 0;
    }

    void ReadHistoryCapacity(const ConsoleRegistry& registry, ConsoleViewState& state)
    {
        const CVarMetadata* cvar = registry.FindCVar("console.history_capacity");
        if (cvar == nullptr || !std::holds_alternative<std::int64_t>(cvar->CurrentValue))
            return;
        const std::int64_t capacity = std::get<std::int64_t>(cvar->CurrentValue);
        if (capacity > 0)
            state.History = ConsoleHistory(static_cast<std::size_t>(capacity));
    }

    // True when a line has been entered. Leaves the input as ImGui's last item.
    bool DrawInput(const ConsoleRegistry& registry, ConsoleViewState& state)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(DebugColors::Live, ">");
        ImGui::SameLine();
        if (state.RefocusInput)
        {
            ImGui::SetKeyboardFocusHere();
            state.RefocusInput = false;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        InputCallbackData callbackData{ &state, &registry };
        constexpr ImGuiInputTextFlags flags =
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory
            | ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackEdit;
        return ImGui::InputText("##console_input", state.Input, sizeof(state.Input), flags, &InputTextCallback,
                                &callbackData);
    }

    void RunInput(const LogHistory& history, ConsoleService& console, const Logger& transcript,
                  ConsoleViewState& state)
    {
        const ConsoleResult result = console.ExecuteLine(state.Input, { .Description = "console ui" }, false);
        LogConsoleExchange(transcript, state.Input, result);
        state.Feed.Pull(history);
        state.History.Push(state.Input);
        state.Input[0] = '\0';
        state.Suggestions.clear();
        state.SelectedSuggestion = -1;
        state.ScrollToBottom = true;
        state.RefocusInput = true;
    }

    // Over the output and just above the input, which must be the last item: it takes
    // no room in the layout. The keyboard stays with the input, whose callback moves
    // the highlight.
    void DrawSuggestions(const ConsoleRegistry& registry, ConsoleViewState& state)
    {
        const int shown = std::min<int>(static_cast<int>(state.Suggestions.size()), kMostSuggestionsShown);
        if (shown == 0)
            return;
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 inputMin = ImGui::GetItemRectMin();
        const ImVec2 size(ImGui::GetItemRectSize().x,
                          static_cast<float>(shown) * ImGui::GetTextLineHeightWithSpacing() + style.WindowPadding.y * 2.0f);
        ImGui::SetCursorScreenPos({ inputMin.x, inputMin.y - size.y - style.ItemSpacing.y });

        ImGui::PushStyleColor(ImGuiCol_ChildBg, style.Colors[ImGuiCol_PopupBg]);
        ImGui::BeginChild("##console_suggest", size, ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoScrollbar
                              | ImGuiWindowFlags_NoSavedSettings);
        for (int i = 0; i < static_cast<int>(state.Suggestions.size()); ++i)
        {
            const bool selected = (i == state.SelectedSuggestion);
            if (ImGui::Selectable(state.Suggestions[static_cast<std::size_t>(i)].c_str(), selected))
            {
                // Click accepts the row (Tab does the same via the input callback).
                // No refocus: SetKeyboardFocusHere selects-all and would wipe it.
                AcceptSuggestion(state, registry, i);
                break; // Suggestions was just rebuilt; stop iterating the old list.
            }
            if (selected)
                ImGui::SetScrollHereY(0.5f);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
}

void DrawConsoleView(const LogHistory& history, ConsoleService& console, const Logger& transcript,
                     ConsoleViewState& state)
{
    state.Feed.Pull(history);
    if (!state.Initialized)
    {
        ReadHistoryCapacity(console.Registry(), state);
        state.Initialized = true;
    }

    DrawFilters(state);
    DrawOutput(state, ImGui::GetFrameHeightWithSpacing());
    if (DrawInput(console.Registry(), state) && state.Input[0] != '\0')
        RunInput(history, console, transcript, state);
    DrawSuggestions(console.Registry(), state);
}
