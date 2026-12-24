#include <logic/selection/SelectionTableDesc.h>

#include <core/json/JsonEquals.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
    constexpr std::string_view kQuerier = "querier";

    [[nodiscard]] std::optional<std::uint8_t> IndexOf(std::span<const std::string> names, std::string_view name)
    {
        const auto found = std::ranges::find(names, name);
        if (found == names.end())
            return std::nullopt;
        return static_cast<std::uint8_t>(found - names.begin());
    }

    constexpr std::size_t kMaxEntities = 255;

    bool CompileEntities(const JsonValue& data, std::vector<std::string>& out, std::vector<std::string>& errors)
    {
        const JsonValue* names = data.Find("entities");
        if (names == nullptr)
            return true;
        bool ok = true;
        for (const JsonValue& name : names->AsArray())
        {
            if (IndexOf(out, name.AsString()))
            {
                errors.push_back(std::format("entity '{}' is declared twice", name.AsString()));
                ok = false;
                continue;
            }
            out.push_back(name.AsString());
        }
        if (out.size() > kMaxEntities)
        {
            errors.push_back(std::format("a table declares at most {} entities", kMaxEntities));
            ok = false;
        }
        return ok;
    }

    bool CompileQuestion(const JsonValue& step, std::span<const std::string> known, SelectionConsiderationDesc& out,
                         std::string_view subject, std::vector<std::string>& errors)
    {
        out.Query = step.Find("query")->AsString();
        const JsonValue* constants = step.Find("arguments");
        out.Constants = constants != nullptr ? *constants : JsonValue(JsonValue::Object{});
        bool ok = true;
        if (const JsonValue* entities = step.Find("entities"))
        {
            for (const auto& [argument, entity] : entities->AsObject())
            {
                const std::string named = entity.IsString() ? entity.AsString() : std::string{};
                const std::optional<std::uint8_t> index = IndexOf(known, named);
                if (!index)
                {
                    errors.push_back(std::format("{}: '{}' is not an entity it can ask about", subject, named));
                    ok = false;
                    continue;
                }
                if (out.Constants.Find(argument) != nullptr)
                {
                    errors.push_back(std::format("{}: argument '{}' is both a constant and an entity", subject,
                                                 argument));
                    ok = false;
                    continue;
                }
                out.EntityArguments.push_back({ argument, *index });
            }
        }
        return ok;
    }

    bool CompileOptions(const JsonValue& data, SelectionTableDesc& out, std::vector<std::string>& errors)
    {
        const JsonValue& options = *data.Find("options");
        if (options.AsArray().empty() || options.AsArray().size() > kMaxSelectionOptions)
        {
            errors.push_back(std::format("a table declares between 1 and {} options", kMaxSelectionOptions));
            return false;
        }
        bool ok = true;
        for (std::size_t index = 0; index < options.AsArray().size(); ++index)
        {
            const JsonValue& authored = options.AsArray()[index];
            SelectionOptionDesc option;
            option.Name = authored.Find("name")->AsString();
            option.CommitSeconds = static_cast<float>(authored.NumberOr("commit_seconds", 0.0));
            const std::string subject = std::format("option {} '{}'", index, option.Name);
            if (std::ranges::any_of(out.Options, [&](const SelectionOptionDesc& other) { return other.Name == option.Name; }))
            {
                errors.push_back(std::format("{}: the name is used twice", subject));
                ok = false;
            }
            if (const JsonValue* considerations = authored.Find("considerations"))
            {
                if (considerations->AsArray().size() > kMaxSelectionConsiderations)
                {
                    errors.push_back(std::format("{}: at most {} considerations", subject, kMaxSelectionConsiderations));
                    ok = false;
                    continue;
                }
                for (std::size_t step = 0; step < considerations->AsArray().size(); ++step)
                {
                    SelectionConsiderationDesc consideration;
                    ok = CompileSelectionConsideration(considerations->AsArray()[step], out.Entities, consideration,
                                                       std::format("{} consideration {}", subject, step), errors)
                        && ok;
                    option.Considerations.push_back(std::move(consideration));
                }
            }
            out.Options.push_back(std::move(option));
        }
        return ok;
    }

    void CompileSelection(const JsonValue& data, SelectionTableDesc& out)
    {
        const JsonValue* selection = data.Find("selection");
        if (selection == nullptr)
            return;
        out.Mode = selection->Find("mode")->AsString() == "pick_from_band" ? SelectionMode::PickFromBand
                                                                           : SelectionMode::Best;
        out.BandWidth = static_cast<float>(selection->NumberOr("band_width", 0.0));
    }

    // Members named by the query's own arguments, which are checked when it binds.
    [[nodiscard]] DataFieldSchema OpenRecord(std::string key, std::string displayName)
    {
        DataFieldSchema field = MakeOptionalDataField(DataFieldKind::Record, std::move(key), std::move(displayName));
        field.OpenMembers = true;
        return field;
    }

    [[nodiscard]] DataFieldSchema NameList(std::string key, std::string displayName, std::string tooltip)
    {
        DataFieldSchema list = MakeOptionalDataField(DataFieldKind::Array, std::move(key), std::move(displayName), std::move(tooltip));
        list.Children.push_back(MakeDataField(DataFieldKind::String, "name", "Name"));
        return list;
    }
}

bool SelectionConsiderationDesc::operator==(const SelectionConsiderationDesc& other) const
{
    return Query == other.Query && EntityArguments == other.EntityArguments && Rule == other.Rule
        && JsonEquals(Constants, other.Constants);
}

bool CompileSelectionConsideration(const JsonValue& step, std::span<const std::string> entities,
                                   SelectionConsiderationDesc& out, std::string_view subject,
                                   std::vector<std::string>& errors)
{
    // Whether a score needs a curve depends on what the query answers, known once it is bound.
    return CompileQuestion(step, entities, out, subject, errors)
        && CompileConsiderationRule(step, "", out.Rule, subject, errors);
}

DataFieldSchema MakeSelectionConsiderationField()
{
    DataFieldSchema consideration = MakeDataField(DataFieldKind::Record, "consideration", "Consideration");
    consideration.Children.push_back(MakeDataField(DataFieldKind::String, "query", "Query",
                                                   "What is asked: an authored query with a numeric answer."));
    consideration.Children.push_back(OpenRecord("entities", "Entity arguments"));
    consideration.Children.push_back(OpenRecord("arguments", "Constant arguments"));
    for (DataFieldSchema& field : MakeConsiderationRuleFields("Score an unmeasured value instead of disqualifying the option."))
        consideration.Children.push_back(std::move(field));
    return consideration;
}

bool CompileSelectionTableDesc(const JsonValue& data, SelectionTableDesc& out, std::vector<std::string>& errors)
{
    std::vector<DataValidationError> problems;
    if (!ValidateDataAgainstSchema(data, MakeSelectionTableSchema(), problems))
    {
        errors.push_back(FormatDataValidationErrors(problems));
        return false;
    }

    out = SelectionTableDesc{};
    const JsonValue* name = data.Find("name");
    out.Name = name != nullptr ? name->AsString() : std::string{};
    out.Entities.push_back(std::string(kQuerier));
    out.SwitchMargin = static_cast<float>(data.NumberOr("switch_margin", 0.0));
    if (const JsonValue* interrupt = data.Find("interrupt"))
        out.Interrupt = ReadTagQueryNames(*interrupt);

    bool ok = CompileEntities(data, out.Entities, errors);
    CompileSelection(data, out);
    ok = CompileOptions(data, out, errors) && ok;
    return ok;
}

DataSchema MakeSelectionTableSchema()
{
    DataFieldSchema considerations = MakeOptionalDataField(DataFieldKind::Array, "considerations", "Considerations");
    considerations.Editor.Widget = "cards";
    considerations.Editor.TitleKey = "query";
    considerations.Children.push_back(MakeSelectionConsiderationField());

    DataFieldSchema option = MakeDataField(DataFieldKind::Record, "option", "Option");
    option.Children.push_back(MakeDataField(DataFieldKind::String, "name", "Name"));
    DataFieldSchema commit = MakeOptionalDataField(DataFieldKind::Float, "commit_seconds", "Commit seconds",
                                      "How long a chosen option is kept before the table reconsiders it.");
    commit.Numeric.Minimum = 0.0;
    option.Children.push_back(std::move(commit));
    option.Children.push_back(std::move(considerations));

    DataFieldSchema options = MakeDataField(DataFieldKind::Array, "options", "Options");
    options.Editor.Widget = "cards";
    options.Editor.TitleKey = "name";
    options.Children.push_back(std::move(option));

    DataFieldSchema mode = MakeDataField(DataFieldKind::Enum, "mode", "Mode");
    for (const char* choice : { "best", "pick_from_band" })
        mode.EnumChoices.push_back(DataEnumChoice{ choice, choice, {} });
    DataFieldSchema selection = MakeOptionalDataField(DataFieldKind::Record, "selection", "Selection");
    selection.Children.push_back(std::move(mode));
    DataFieldSchema bandWidth = MakeOptionalDataField(DataFieldKind::Float, "band_width", "Band width");
    bandWidth.Numeric.Minimum = 0.0;
    selection.Children.push_back(std::move(bandWidth));

    DataFieldSchema margin = MakeOptionalDataField(DataFieldKind::Float, "switch_margin", "Switch margin",
                                      "How much more another option must score to replace the current one.");
    margin.Numeric.Minimum = 0.0;

    DataFieldSchema root;
    root.Kind = DataFieldKind::Record;
    root.Children.push_back(MakeOptionalDataField(DataFieldKind::String, "name", "Name"));
    root.Children.push_back(NameList("entities", "Entities", "Entities the caller binds besides the querier."));
    root.Children.push_back(std::move(margin));
    root.Children.push_back(std::move(selection));
    root.Children.push_back(MakeTagQueryNamesField("interrupt", "Interrupt"));
    root.Children.push_back(std::move(options));

    DataSchema schema;
    schema.TypeName = std::string(kSelectionTableTypeName);
    schema.DisplayName = "Selection table";
    schema.Description = "Which of several options a querier takes, scored by curves over what it asks.";
    schema.Root = std::move(root);
    return schema;
}
