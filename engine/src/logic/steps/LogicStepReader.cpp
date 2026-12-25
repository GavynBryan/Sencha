#include <logic/steps/LogicStepReader.h>

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <array>
#include <format>

namespace
{
constexpr std::array kWiredMembers = { std::string_view("key"), std::string_view("next"), kLogicDrawnAt };

std::string KindsTaken(const LogicStepReading& reading)
{
    std::string names;
    for (const LogicStepKind* kind : LogicStepKinds())
        if (reading.TakesKind(*kind))
            names += std::format("{}'{}'", names.empty() ? "" : ", ", kind->What.Name);
    return names;
}

// Every member it needs, and none it does not take.
bool HasItsMembers(const JsonValue& authored, const LogicStepKind& kind, std::span<const std::string_view> shared,
                   std::string_view where, const AuthoredDescReading& reading)
{
    std::vector<std::string_view> own = LogicMemberNames(kind.Members);
    own.push_back(kind.What.Name);
    bool ok = reading.OnlyMembers(authored, own, shared, where);
    for (const LogicStepMember& member : kind.Members)
        if (member.Needed && authored.Find(member.Name) == nullptr)
            ok = reading.Refuse(where, std::format("'{}' is needed. {}", member.Name, member.Summary));
    return ok;
}

// `shared` are the members it takes whatever its kind.
bool ReadStep(const JsonValue& authored, std::span<const std::string_view> shared, const std::string& place,
              LogicStepDesc& out, LogicStepReading& reading)
{
    const LogicStepKind* kind = LogicStepKindOf(authored);
    if (kind == nullptr || !reading.TakesKind(*kind))
        return reading.Refuse(place, std::format("says what it does with one of {}", KindsTaken(reading)));
    out.About = AuthoredTextMember(authored, kind->What.Name);
    const std::string where = out.About.empty() ? place : std::format("{} '{}'", place, out.About);
    if (!HasItsMembers(authored, *kind, shared, where, reading))
    {
        out.StopsOnFailure = true;
        return false;
    }
    out.StopsOnFailure = false;
    if (!kind->Read(authored, where, out, reading))
        return false;
    out.Kind = kind;
    return true;
}

// Reads one line of commands into `Steps`, every exit's own commands right after the command they belong to.
class CommandLine
{
public:
    CommandLine(std::vector<LogicStepDesc>& steps, const AuthoredDescReading& reading)
        : Steps(steps)
        , Reading(reading)
    {
    }

    bool Read(const JsonValue::Array& commands, const std::string& name, const std::string& then)
    {
        bool ok = true;
        for (std::size_t i = 0; i < commands.size(); ++i)
            ok = Command(commands[i], LogicCommandKey(name, i), i + 1 < commands.size() ? LogicCommandKey(name, i + 1) : then) && ok;
        return ok;
    }

private:
    bool Command(const JsonValue& authored, const std::string& key, const std::string& next)
    {
        LogicStepDesc step;
        step.Key = key;
        // One nobody can read stops unless it says to go on: it may have meant to.
        step.StopsOnFailure = !authored.IsObject() || AuthoredTextMember(authored, "on_failure") != "continue";
        step.Exits.push_back({ .Name = "next", .To = next });
        LogicStepReading reading(Reading, LogicStepSpelling::Line);
        const bool ok = authored.IsObject() ? ReadStep(authored, {}, key, step, reading)
                                            : reading.Refuse(key, "a command is an object");
        const std::size_t at = Steps.size();
        const std::string after = step.StopsOnFailure ? std::string() : next;
        Steps.push_back(std::move(step));
        return AtExits(reading, at, after) && ok;
    }

    bool AtExits(const LogicStepReading& reading, std::size_t step, const std::string& after)
    {
        bool ok = true;
        for (const LogicStepReading::CommandsAtExit& exit : reading.Commands())
        {
            const std::string name = LogicCommandListAt(Steps[step].Key, Steps[step].Exits[exit.Exit].Name);
            Steps[step].Exits[exit.Exit].To = LogicCommandKey(name, 0);
            ok = Read(exit.Commands->AsArray(), name, after) && ok;
        }
        return ok;
    }

    std::vector<LogicStepDesc>& Steps;
    const AuthoredDescReading& Reading;
};

bool ReadWiredStep(const JsonValue& authored, const std::string& place, LogicStepDesc& out,
                   const AuthoredDescReading& reading)
{
    LogicStepReading wired(reading, LogicStepSpelling::Keys);
    if (!wired.Exit("next", authored.Find("next"), place, out)
        || !ReadStep(authored, kWiredMembers, place, out, wired))
        return false;
    return out.Kind->Part != LogicStepPart::Finish || authored.Find("next") == nullptr
        || reading.Refuse(place, "the flow ends at it, so it has no 'next'");
}
} // namespace

std::string LogicCommandKey(std::string_view list, std::size_t index)
{
    return std::format("{} {}", list, index + 1);
}

std::string LogicCommandListAt(std::string_view command, std::string_view exit)
{
    return std::format("{} {}", command, exit);
}

bool LogicStepReading::TakesKind(const LogicStepKind& kind) const
{
    return kind.InCommands || Spelling == LogicStepSpelling::Keys;
}

bool LogicStepReading::Choice(const JsonValue& authored, const LogicStepMember& member, std::string_view where,
                              std::size_t& out) const
{
    out = 0;
    if (authored.Find(member.Name) == nullptr)
        return true;
    const auto chosen = std::ranges::find(member.Choices, AuthoredTextMember(authored, member.Name),
                                          &LogicMemberChoice::Name);
    if (chosen != member.Choices.end())
    {
        out = static_cast<std::size_t>(chosen - member.Choices.begin());
        return true;
    }
    std::string names;
    for (const LogicMemberChoice& choice : member.Choices)
        names += std::format("{}\"{}\"",
                             names.empty()                          ? ""
                             : &choice == &member.Choices.back()    ? " or "
                                                                    : ", ",
                             choice.Name);
    return Refuse(where, std::format("'{}' is {}", member.Name, names));
}

bool LogicStepReading::Branch(std::string name, const JsonValue* authored, std::string_view where, LogicStepDesc& step)
{
    const bool read = Exit(std::move(name), authored, where, step);
    step.Exits.back().Inside = true;
    return read;
}

bool LogicStepReading::Exit(std::string name, const JsonValue* authored, std::string_view where, LogicStepDesc& step)
{
    LogicExitDesc& exit = step.Exits.emplace_back();
    exit.Name = std::move(name);
    if (authored == nullptr)
        return true;
    if (Spelling == LogicStepSpelling::Line)
    {
        if (!authored->IsArray() || authored->AsArray().empty())
            return Refuse(where, std::format("'{}' is a list of commands", exit.Name));
        AtExits.push_back({ .Exit = step.Exits.size() - 1, .Commands = authored });
        return true;
    }
    if (!authored->IsString() || authored->AsString().empty())
        return Refuse(where, std::format("'{}' names the step it leads to", exit.Name));
    exit.To = authored->AsString();
    return true;
}

bool ReadLogicSteps(const JsonValue* authored, std::string_view path, std::vector<LogicStepDesc>& out,
                    const AuthoredDescReading& reading)
{
    if (authored == nullptr)
        return true;
    if (!authored->IsArray())
        return reading.Refuse(path, "'steps' is a list");
    bool ok = true;
    for (std::size_t i = 0; i < authored->AsArray().size(); ++i)
    {
        const JsonValue& each = authored->AsArray()[i];
        const std::string place = std::format("{}step {}", path, i + 1);
        LogicStepDesc step;
        if (!each.IsObject())
            ok = reading.Refuse(place, "a step is an object");
        else if (!reading.Name(each, "key", "the step", place, step.Key))
            ok = false;
        else
            ok = ReadWiredStep(each, std::format("{}{}", path, step.Key), step, reading) && ok;
        out.push_back(std::move(step));
    }
    return ok;
}

bool ReadLogicCommands(const JsonValue* authored, std::vector<LogicStepDesc>& out, const AuthoredDescReading& reading)
{
    if (authored == nullptr)
        return true;
    if (!authored->IsArray())
    {
        reading.Errors.push_back("'commands' is a list");
        return false;
    }
    return CommandLine(out, reading).Read(authored->AsArray(), std::string(kLogicCommandList), {});
}
