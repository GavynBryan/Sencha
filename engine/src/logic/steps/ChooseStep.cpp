#include "LogicStepKindList.h"

#include <core/metadata/EnumSchema.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>
#include <logic/steps/LogicStepRun.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>

namespace
{
enum class ChoiceOrder : std::uint8_t
{
    First,
    Random,
    Shuffled,
    InOrder,
};

struct ChoiceOrderName
{
    std::string_view Name;
    ChoiceOrder Order = ChoiceOrder::First;
};

constexpr std::array<ChoiceOrderName, 4> kChoiceOrders = { {
    { "first", ChoiceOrder::First },
    { "random", ChoiceOrder::Random },
    { "shuffled", ChoiceOrder::Shuffled },
    { "in_order", ChoiceOrder::InOrder },
} };

// One bit each in LogicChoicePlace::Taken.
constexpr std::size_t kMostOptions = 32;

struct ChooseOptionDesc
{
    std::vector<AuthoredConditionDesc> When;
    double Weight = 1.0;
};

struct ChooseStepDesc
{
    ChoiceOrder Order = ChoiceOrder::First;
    // Option i leads out of exit i + 1; the last exit is for when none may be taken.
    std::vector<ChooseOptionDesc> Options;
};

struct CompiledChooseOption
{
    std::vector<std::uint16_t> When;
    float Weight = 1.0f;
};

struct CompiledChooseStep
{
    ChoiceOrder Order = ChoiceOrder::First;
    std::vector<CompiledChooseOption> Options;
    std::uint16_t Place = 0;
};

bool ReadChooseOption(const JsonValue& authored, const std::string& where, std::size_t number, LogicStepDesc& step,
                      ChooseOptionDesc& out, LogicStepReading& reading)
{
    static constexpr std::array<std::string_view, 3> kMembers = { "when", "weight", "do" };
    if (!authored.IsObject())
        return reading.Refuse(where, "an option is an object");
    const JsonValue* weight = authored.Find("weight");
    if (weight != nullptr && (!weight->IsNumber() || !(weight->AsNumber() > 0.0) || !std::isfinite(weight->AsNumber())))
        return reading.Refuse(where, "'weight' is a number above zero");
    out.Weight = weight != nullptr ? weight->AsNumber() : 1.0;
    return reading.OnlyMembers(authored, kMembers, where)
        && ReadAuthoredConditions(authored, "when", std::format("{} condition", where), out.When, reading)
        && reading.Exit(std::format("option {}", number), authored.Find("do"), where, step);
}

bool ReadChooseStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    ChooseStepDesc choose;
    const auto order = std::ranges::find(kChoiceOrders, std::string_view(out.About), &ChoiceOrderName::Name);
    if (order == kChoiceOrders.end())
        return reading.Refuse(where, "'choose' is \"first\", \"random\", \"shuffled\" or \"in_order\"");
    choose.Order = order->Order;
    out.Shape.NextIsDefault = true;
    const JsonValue* options = authored.Find("options");
    if (options == nullptr || !options->IsArray() || options->AsArray().empty())
        return reading.Refuse(where, "'options' is a list");
    if (options->AsArray().size() > kMostOptions)
        return reading.Refuse(where, std::format("chooses among at most {} options", kMostOptions));
    bool ok = true;
    for (std::size_t i = 0; i < options->AsArray().size(); ++i)
        ok = ReadChooseOption(options->AsArray()[i], std::format("{} option {}", where, i + 1), i + 1, out,
                              choose.Options.emplace_back(), reading)
            && ok;
    return ok && reading.Exit("none", authored.Find("none"), where, out) && SetLogicBody(out, std::move(choose));
}

bool CompileChooseStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                       CompiledLogicStep& out)
{
    const ChooseStepDesc& authored = LogicBodyOf<ChooseStepDesc>(desc);
    CompiledChooseStep compiled{ .Order = authored.Order, .Options = {}, .Place = compilation.AddChoice(out) };
    for (std::size_t i = 0; i < authored.Options.size(); ++i)
        compiled.Options.push_back(
            { .When = compilation.Values.EachCondition(authored.Options[i].When,
                                                       std::format("{} option {} condition", where, i + 1)),
              .Weight = static_cast<float>(authored.Options[i].Weight) });
    return SetLogicBody(out, std::move(compiled));
}

// One bit for each option whose conditions hold.
std::uint32_t OptionsAllowed(const CompiledChooseStep& choose, LogicStepRun& run)
{
    std::uint32_t allowed = 0;
    for (std::size_t i = 0; i < choose.Options.size(); ++i)
        if (run.Evaluator.AnswerAll(run.Table.Conditions, choose.Options[i].When, run.Read) == ConditionAnswer::Yes)
            allowed |= 1u << i;
    return allowed;
}

std::uint32_t DrawnOption(const CompiledChooseStep& choose, std::uint32_t among, LogicChoices& choices)
{
    float total = 0.0f;
    for (std::uint32_t rest = among; rest != 0; rest &= rest - 1)
        total += choose.Options[static_cast<std::size_t>(std::countr_zero(rest))].Weight;
    float left = choices.Draw() * total;
    std::uint32_t option = 0;
    for (std::uint32_t rest = among; rest != 0; rest &= rest - 1)
    {
        option = static_cast<std::uint32_t>(std::countr_zero(rest));
        left -= choose.Options[option].Weight;
        if (left < 0.0f)
            break;
    }
    return option;
}

// Each option once before any comes again. When all that may be taken have been, it starts over.
std::uint32_t ShuffledOption(const CompiledChooseStep& choose, std::uint32_t allowed, LogicChoices& choices)
{
    LogicChoicePlace& place = choices.Places[choose.Place];
    if ((allowed & ~place.Taken) == 0)
        place.Taken = 0;
    const std::uint32_t option = DrawnOption(choose, allowed & ~place.Taken, choices);
    place.Taken |= 1u << option;
    return option;
}

std::uint32_t OptionInOrder(const CompiledChooseStep& choose, std::uint32_t allowed, LogicChoices& choices)
{
    LogicChoicePlace& place = choices.Places[choose.Place];
    const std::uint32_t ahead = allowed & ~((1u << place.Next) - 1u);
    const std::uint32_t option = static_cast<std::uint32_t>(std::countr_zero(ahead != 0 ? ahead : allowed));
    place.Next = (option + 1) % static_cast<std::uint32_t>(choose.Options.size());
    return option;
}

std::uint32_t ChosenOption(const CompiledChooseStep& choose, std::uint32_t allowed, LogicChoices& choices)
{
    switch (choose.Order)
    {
    case ChoiceOrder::Random: return DrawnOption(choose, allowed, choices);
    case ChoiceOrder::Shuffled: return ShuffledOption(choose, allowed, choices);
    case ChoiceOrder::InOrder: return OptionInOrder(choose, allowed, choices);
    case ChoiceOrder::First: break;
    }
    return static_cast<std::uint32_t>(std::countr_zero(allowed));
}

LogicStepResult RunChooseStep(const CompiledLogicStep& step, LogicStepRun& run)
{
    const CompiledChooseStep& choose = LogicBodyOf<CompiledChooseStep>(step);
    if (run.Choices == nullptr)
        return { .What = LogicStepResult::Kind::Failed, .Answer = VerbAdmission::Unavailable };
    const std::uint32_t allowed = OptionsAllowed(choose, run);
    if (allowed == 0)
        return { .Exit = static_cast<std::uint16_t>(choose.Options.size() + 1) };
    return { .Exit = static_cast<std::uint16_t>(ChosenOption(choose, allowed, *run.Choices) + 1) };
}

constexpr std::array<std::string_view, 2> kMembers = { "options", "none" };
} // namespace

const LogicStepKind kChooseStep{
    .Member = "choose",
    .Label = "Choose",
    .Summary = "Takes one of several ways: the first that may be taken, one at random, each once before any again, "
               "or each in turn.",
    .Part = LogicStepPart::Act,
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadChooseStep,
    .Result = nullptr,
    .Compile = CompileChooseStep,
    .Run = RunChooseStep,
};
