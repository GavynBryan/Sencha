#include <logic/steps/LogicStepReader.h>

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <array>
#include <format>

namespace
{
constexpr std::array<std::string_view, 2> kWiredMembers = { "key", "next" };

const LogicStepKind* KindOf(const JsonValue& authored)
{
    const auto found = std::ranges::find_if(
        LogicStepKinds(), [&](const LogicStepKind* kind) { return authored.Find(kind->Member) != nullptr; });
    return found != LogicStepKinds().end() ? *found : nullptr;
}

std::string KindsTaken(const LogicStepReading& reading)
{
    std::string names;
    for (const LogicStepKind* kind : LogicStepKinds())
        if (reading.TakesKind(*kind))
            names += std::format("{}'{}'", names.empty() ? "" : ", ", kind->Member);
    return names;
}

bool OnlyKnownMembers(const JsonValue& authored, const LogicStepKind& kind, std::span<const std::string_view> shared,
                      std::string_view where, const AuthoredDescReading& reading)
{
    std::vector<std::string_view> own(kind.Members.begin(), kind.Members.end());
    own.push_back(kind.Member);
    return reading.OnlyMembers(authored, own, shared, where);
}

// `shared` are the members it takes whatever its kind.
bool ReadStep(const JsonValue& authored, std::span<const std::string_view> shared, const std::string& place,
              LogicStepDesc& out, LogicStepReading& reading)
{
    const LogicStepKind* kind = KindOf(authored);
    if (kind == nullptr || !reading.TakesKind(*kind))
        return reading.Refuse(place, std::format("says what it does with one of {}", KindsTaken(reading)));
    out.About = AuthoredTextMember(authored, kind->Member);
    const std::string where = out.About.empty() ? place : std::format("{} '{}'", place, out.About);
    if (!OnlyKnownMembers(authored, *kind, shared, where, reading))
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
            ok = Command(commands[i], KeyOf(name, i), i + 1 < commands.size() ? KeyOf(name, i + 1) : then) && ok;
        return ok;
    }

private:
    static std::string KeyOf(const std::string& name, std::size_t index)
    {
        return std::format("{} {}", name, index + 1);
    }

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
            const std::string name = std::format("{} {}", Steps[step].Key, Steps[step].Exits[exit.Exit].Name);
            Steps[step].Exits[exit.Exit].To = KeyOf(name, 0);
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

bool LogicStepReading::TakesKind(const LogicStepKind& kind) const
{
    return kind.InCommands || Spelling == LogicStepSpelling::Keys;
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
    return CommandLine(out, reading).Read(authored->AsArray(), "command", {});
}
