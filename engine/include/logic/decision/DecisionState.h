#pragma once

#include <authored/AuthoredAnnotations.h>
#include <authored/AuthoredParameters.h>
#include <core/metadata/EnumSchema.h>
#include <logic/decision/DecisionRule.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

inline constexpr std::uint32_t kMaxDecisionStates = 16;
// From one state, and from any state.
inline constexpr std::uint32_t kMaxDecisionExits = 16;

// How a state chooses among its tactics.
enum class DecisionChoice : std::uint8_t
{
    Best,
    NearBest,
    First,
};

template <>
struct EnumSchema<DecisionChoice>
{
    static constexpr std::array Values = {
        EnumValue{ DecisionChoice::Best, "best", "Best score", "The one that scores highest." },
        EnumValue{ DecisionChoice::NearBest, "near_best", "Any near the best",
                   "One of those that score within the band width of the best, drawn again at each decision." },
        EnumValue{ DecisionChoice::First, "first", "First that can run", "The first in the list whose needs hold." },
    };
};

// What must have happened for an exit to be taken, beside its conditions.
enum class DecisionExitEvent : std::uint8_t
{
    Done,
    NothingPossible,
};

template <>
struct EnumSchema<DecisionExitEvent>
{
    static constexpr std::array Values = {
        EnumValue{ DecisionExitEvent::Done, "done", "Done", "The tactic's ability has just ended." },
        EnumValue{ DecisionExitEvent::NothingPossible, "nothing_possible", "Nothing possible",
                   "None of the state's tactics can run." },
    };
};

// A tactic an agent may choose, and what makes this agent choose it.
struct SENCHA_RECORD DecisionTacticUse
{
    SENCHA_FIELD("name") SENCHA_LABEL("Name") SENCHA_TOOLTIP("What the agent calls it; logs and variants name it by this.")
    SENCHA_STABLE_KEY
    std::string Name{};

    SENCHA_FIELD("tactic") SENCHA_LABEL("Tactic") SENCHA_TOOLTIP("What it does, shared by every agent that uses it.")
    SENCHA_DATA_ASSET("decision.tactic")
    std::string Tactic{};

    SENCHA_FIELD("parameters") SENCHA_LABEL("Settings")
    SENCHA_TOOLTIP("What this agent gives the tactic's parameters, in place of their defaults.")
    SENCHA_WIDGET("cards") SENCHA_PARAMETERS_OF("tactic") SENCHA_OPTIONAL
    std::vector<AuthoredParameterValue> Parameters{};

    SENCHA_FIELD("hold_for") SENCHA_LABEL("Hold for") SENCHA_TOOLTIP("Seconds it is kept once chosen.") SENCHA_UNITS("s")
    SENCHA_MIN(0) SENCHA_OPTIONAL
    float HoldFor = 0.0f;

    SENCHA_FIELD("prefers") SENCHA_LABEL("Prefers") SENCHA_TOOLTIP("What makes it score well against the others.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("query") SENCHA_OPTIONAL
    std::vector<DecisionRule> Prefers{};

    // Refuses a preference that only passes or fails: a tactic's needs say what must be true.
    static std::string Finish(DecisionTacticUse& use);
    bool operator==(const DecisionTacticUse&) const = default;
};

// A way out of a state. Docs: docs/gameplay/decision-agent.md, "States".
struct SENCHA_RECORD DecisionExit
{
    SENCHA_FIELD("to") SENCHA_LABEL("To") SENCHA_TOOLTIP("The state it leads to.")
    std::string To{};

    SENCHA_FIELD("when") SENCHA_LABEL("When") SENCHA_TOOLTIP("What must be true to take it.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("query") SENCHA_OPTIONAL
    std::vector<DecisionRule> When{};

    SENCHA_FIELD("on") SENCHA_LABEL("On") SENCHA_TOOLTIP("What must have happened to take it.") SENCHA_OPTIONAL
    std::optional<DecisionExitEvent> On{};

    SENCHA_FIELD("tactic") SENCHA_LABEL("Tactic") SENCHA_TOOLTIP("Which tactic must be done, by its name; any when empty.")
    SENCHA_OPTIONAL
    std::string Tactic{};

    SENCHA_FIELD("interrupts") SENCHA_LABEL("Interrupts")
    SENCHA_TOOLTIP("Taken even before the state's 'stay at least' is over, or while an ability that commits runs.")
    SENCHA_OPTIONAL
    bool Interrupts = false;

    static std::string Finish(DecisionExit& exit);
    bool operator==(const DecisionExit&) const = default;
};

// A situation an agent is in: what it may do there and what takes it out.
struct SENCHA_RECORD DecisionState
{
    SENCHA_FIELD("name") SENCHA_LABEL("Name") SENCHA_TOOLTIP("What exits, logs and variants name it by.")
    SENCHA_STABLE_KEY
    std::string Name{};

    SENCHA_FIELD("choose") SENCHA_LABEL("Choose") SENCHA_TOOLTIP("How it chooses among its tactics.") SENCHA_OPTIONAL
    DecisionChoice Choose = DecisionChoice::Best;

    SENCHA_FIELD("switch_margin") SENCHA_LABEL("Switch margin")
    SENCHA_TOOLTIP("How much more another tactic must score to replace the current one, when the best is chosen.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float SwitchMargin = 0.0f;

    SENCHA_FIELD("band_width") SENCHA_LABEL("Band width")
    SENCHA_TOOLTIP("How far below the best score a tactic may be and still be drawn.") SENCHA_MIN(0) SENCHA_OPTIONAL
    float BandWidth = 0.0f;

    SENCHA_FIELD("stay_at_least") SENCHA_LABEL("Stay at least")
    SENCHA_TOOLTIP("Seconds before an exit that does not interrupt is taken.") SENCHA_UNITS("s") SENCHA_MIN(0) SENCHA_OPTIONAL
    float StayAtLeast = 0.0f;

    SENCHA_FIELD("tactics") SENCHA_LABEL("Tactics")
    SENCHA_TOOLTIP("What it chooses among; with none it stands idle until an exit leads out.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("name")
    std::vector<DecisionTacticUse> Tactics{};

    SENCHA_FIELD("exits") SENCHA_LABEL("Exits") SENCHA_TOOLTIP("What takes the agent out, and to where. The first that can be taken is.")
    SENCHA_WIDGET("cards") SENCHA_TITLED_BY("to") SENCHA_OPTIONAL
    std::vector<DecisionExit> Exits{};

    [[nodiscard]] bool Lists(std::string_view tactic) const;
    static std::string Finish(DecisionState& state);
    bool operator==(const DecisionState&) const = default;
};

#if !defined(SENCHA_CODEGEN)
#  include <logic/decision/DecisionState.sencha.h>
#endif
