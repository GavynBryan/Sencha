#include "authoring/AbilityDefinitionAuthoring.h"

#include "authoring/AbilityPartNames.h"
#include "data/DataDocument.h"
#include "data/DataPath.h"
#include "data/DataProperties.h"
#include "json/JsonObjectEdit.h"
#include "properties/SettingProperties.h"
#include "vocabulary/ProjectVocabulary.h"

#include <abilities/AbilityDefinitionData.h>
#include <abilities/AbilityDefinitionResolve.h>
#include <abilities/AbilityValueNames.h>
#include <abilities/AbilityValueShape.h>

#include <algorithm>
#include <array>
#include <utility>

namespace
{
// A field that names a part, where it stands.
struct NamingPlace
{
    // What has the field: an op, a transition, a condition, the cooldown.
    const JsonValue& Owner;
    bool InPulse = false;
    const VocabularyCatalog& Names;
};

using PartFits = bool (*)(const NamingPlace& at, const JsonValue& part);

bool HoldsAnswer(const NamingPlace& at, const JsonValue& local)
{
    const AuthoredQueryRegistry& queries = at.Names.Queries();
    const AuthoredQueryDefinition* query = queries.Get(queries.Find(ReadMemberString(at.Owner, "query")));
    const std::optional<AbilityLocalType> type = AbilityTypeOfLocal(local);
    return query == nullptr || (type && CanHoldAbilityAnswer(*type, query->Result));
}

bool IsSettable(const NamingPlace&, const JsonValue& local)
{
    const std::optional<AbilityLocalType> type = AbilityTypeOfLocal(local);
    return type && CanSetAbilityLocal(*type);
}

bool IsList(const NamingPlace&, const JsonValue& local)
{
    return AbilityTypeOfLocal(local) == AbilityLocalType::Entities;
}

bool IsHit(const NamingPlace&, const JsonValue& local)
{
    return AbilityTypeOfLocal(local) == AbilityLocalType::Hit;
}

bool IsAnyPhase(const NamingPlace&, const JsonValue&)
{
    return true;
}

bool IsTagParameter(const NamingPlace&, const JsonValue& parameter)
{
    return ReadMemberString(parameter, "type") == "tag";
}

AbilityCostTiming TimingOf(const JsonValue& group)
{
    return FindAbilityNamed(kAbilityCostTimingNames, ReadMemberString(group, "when"))
        .value_or(AbilityCostGroupDecl{}.Timing);
}

bool IsPaidHere(const NamingPlace& at, const JsonValue& group)
{
    const AbilityCostRepeat repeat = FindAbilityNamed(kAbilityCostRepeatNames, ReadMemberString(group, "repeat"))
                                         .value_or(AbilityCostGroupDecl{}.Repeat);
    return CanCommitPay(TimingOf(group), repeat, at.InPulse);
}

bool IsPaidByACommit(const NamingPlace&, const JsonValue& group)
{
    return TimingOf(group) == AbilityCostTiming::Commit;
}

// A field that names a part of the ability it is in.
struct NamingField
{
    std::string_view Member;
    // The list the parts it can name are in.
    std::string_view List;
    PartFits Fits = nullptr;
    // Said where none fits.
    std::string_view NoneFits;
    // It is a list of names, each picked by itself.
    bool Several = false;
    // It may name the end of the ability instead.
    bool OrEnd = false;
};

constexpr std::array<NamingField, 9> kNamingFields{ {
    { .Member = "into", .List = "locals", .Fits = HoldsAnswer,
      .NoneFits = "No local here can hold the answer. Add one under Locals." },
    { .Member = "local", .List = "locals", .Fits = IsSettable,
      .NoneFits = "No local here can be set. Add one under Locals, of any type but hit and entities." },
    { .Member = "targets", .List = "locals", .Fits = IsList,
      .NoneFits = "No local here is a list of entities. Add one under Locals, of type entities." },
    { .Member = "hit", .List = "locals", .Fits = IsHit,
      .NoneFits = "No local here is a hit. Add one under Locals, of type hit." },
    { .Member = "to", .List = "phases", .Fits = IsAnyPhase, .NoneFits = {}, .OrEnd = true },
    { .Member = "all_params", .List = "parameters", .Fits = IsTagParameter,
      .NoneFits = "No parameter here is a tag. Add one under Parameters, of type tag.", .Several = true },
    { .Member = "none_params", .List = "parameters", .Fits = IsTagParameter,
      .NoneFits = "No parameter here is a tag. Add one under Parameters, of type tag.", .Several = true },
    { .Member = "groups", .List = "costs", .Fits = IsPaidHere,
      .NoneFits = "No cost here can be paid by this. Add one under Costs, paid on commit: each pulse if this op is "
                  "done each pulse, else once.",
      .Several = true },
    { .Member = "group", .List = "costs", .Fits = IsPaidByACommit,
      .NoneFits = "No cost here is paid by a commit. Add one under Costs, paid on commit." },
} };

struct FoundField
{
    const NamingField& Field;
    // The path of what has it.
    std::string_view Owner;
    bool InPulse = false;
};

// The naming field `key` is, or is one name of.
std::optional<FoundField> NamingFieldAt(std::string_view key)
{
    const std::vector<DataPathStep> steps = ParseDataPath(key).value_or(std::vector<DataPathStep>{});
    const bool isOneOfSeveral = !steps.empty() && steps.back().Kind == DataPathStepKind::Index;
    const std::size_t stepsToMember = isOneOfSeveral ? 2 : 1;
    if (steps.size() < stepsToMember)
        return std::nullopt;
    const DataPathStep& member = steps[steps.size() - stepsToMember];
    const auto field = std::ranges::find(kNamingFields, member.Key, &NamingField::Member);
    if (member.Kind != DataPathStepKind::Member || field == kNamingFields.end() || field->Several != isOneOfSeveral)
        return std::nullopt;
    const std::string_view named = isOneOfSeveral ? *DataPathParent(key) : key;
    return FoundField{ .Field = *field, .Owner = DataPathParent(named).value_or(kDataPathRoot),
                       .InPulse = std::ranges::find(steps, "while", &DataPathStep::Key) != steps.end() };
}

constexpr std::string_view kEndTheAbility = "End the ability";

std::vector<AbilityPart> PartsListedFor(const NamingField& field, const JsonValue& ability)
{
    return AbilityPartsIn(ability, field.List, field.OrEnd ? kEndTheAbility : std::string_view{});
}

std::vector<AbilityPart> PartsFitting(const NamingField& field, const NamingPlace& at, const JsonValue& ability)
{
    std::vector<AbilityPart> parts = PartsListedFor(field, ability);
    std::erase_if(parts, [&](const AbilityPart& part) { return !field.Fits(at, *part.Written); });
    if (field.OrEnd)
        parts.push_back({ .Name = std::string(kEndTheAbility), .Key = "end" });
    return parts;
}

// What `key` is called among all there are, whether or not it fits; itself where there is no such part.
std::string NameOfPart(const NamingField& field, const JsonValue& ability, const std::string& key,
                       const std::vector<AbilityPart>& fitting)
{
    for (const std::vector<AbilityPart>& parts : { fitting, PartsListedFor(field, ability) })
        if (const auto found = std::ranges::find(parts, key, &AbilityPart::Key); found != parts.end())
            return found->Name;
    return key;
}

const DataFieldSchema* MemberField(const DataFieldSchema* record, std::string_view key)
{
    return record != nullptr ? FindChild(UnwrapDataField(*record), key) : nullptr;
}

const DataFieldSchema* OpFields(const DataSchema& ability)
{
    const DataFieldSchema* phases = MemberField(&ability.Root, "phases");
    const DataFieldSchema* entered = MemberField(phases != nullptr ? DataFieldElement(*phases) : nullptr, "enter");
    return entered != nullptr ? DataFieldElement(*entered) : nullptr;
}

// Whether `key` is of one op in a phase's lists.
bool IsOpKey(std::string_view key)
{
    const std::vector<DataPathStep> steps = ParseDataPath(key).value_or(std::vector<DataPathStep>{});
    constexpr std::array<std::string_view, 4> kOpLists{ "enter", "ops", "hold", "exit" };
    return steps.size() > 1 && steps.back().Kind != DataPathStepKind::Member
        && std::ranges::find(kOpLists, steps[steps.size() - 2].Key) != kOpLists.end();
}

void OfferOnlyFieldsOfItsKind(PropertyNode& op, const JsonValue& written, const DataFieldSchema& fields)
{
    const std::optional<AbilityOpKind> kind = AbilityOpKindOf(written);
    const auto add = std::ranges::find(op.Descriptor.Verbs, "add", &PropertyVerb::Id);
    if (!kind || add == op.Descriptor.Verbs.end())
        return;
    const std::span<const std::string_view> members = AbilityOpMembers(*kind);
    std::erase_if(add->Choices, [&](const std::string& offered) {
        const auto field = std::ranges::find(fields.Children, offered, &DataFieldDisplayName);
        return field != fields.Children.end() && std::ranges::find(members, field->Key) == members.end();
    });
    if (add->Choices.empty())
        op.Descriptor.Verbs.erase(add);
}

class AbilityDefinitionAuthoring final : public IDataSubtypeAuthoring
{
public:
    explicit AbilityDefinitionAuthoring(ProjectVocabulary& vocabulary)
        : Vocabulary(vocabulary)
    {
    }

    [[nodiscard]] std::string_view Subtype() const override { return kAbilityDefinitionType; }

    void Refine(std::vector<PropertyNode>& nodes, const DataDocument& document, const DataSchema& schema) const override
    {
        if (const JsonValue* ability = document.WholeData())
            RefineAll(nodes, *ability, schema);
    }

    [[nodiscard]] DataSubtypeEdit Write(std::string_view key, std::string_view value, JsonValue& data,
                                        const DataSchema& schema) const override
    {
        const std::optional<FoundField> found = NamingFieldAt(key);
        if (!found)
            return DataSubtypeEdit::NotMine;
        JsonValue* written = FindDataValue(data, schema.Root, key);
        if (written == nullptr)
            return DataSubtypeEdit::Gone;
        const std::string now = written->IsString() ? written->AsString() : std::string{};
        const std::vector<AbilityPart> fitting = Offered(*found, data, schema);
        if (value == NameOfPart(found->Field, data, now, fitting))
            return DataSubtypeEdit::Unchanged;
        const auto chosen = std::ranges::find(fitting, value, &AbilityPart::Name);
        if (chosen == fitting.end())
            return DataSubtypeEdit::Refused;
        *written = JsonValue(chosen->Key);
        return DataSubtypeEdit::Applied;
    }

private:
    [[nodiscard]] std::vector<AbilityPart> Offered(const FoundField& found, const JsonValue& ability,
                                                   const DataSchema& schema) const
    {
        const JsonValue* owner = FindDataValue(ability, schema.Root, found.Owner);
        if (owner == nullptr)
            return {};
        return PartsFitting(found.Field, { .Owner = *owner, .InPulse = found.InPulse, .Names = Vocabulary.Names() },
                            ability);
    }

    void RefineAll(std::vector<PropertyNode>& nodes, const JsonValue& ability, const DataSchema& schema) const
    {
        for (std::size_t i = 0; i < nodes.size(); ++i)
        {
            RefineAll(nodes[i].Children, ability, schema);
            if (const DataFieldSchema* fields = IsOpKey(nodes[i].Key) ? OpFields(schema) : nullptr)
                if (const JsonValue* op = FindDataValue(ability, schema.Root, nodes[i].Key))
                    OfferOnlyFieldsOfItsKind(nodes[i], *op, *fields);
            const std::optional<FoundField> found = NamingFieldAt(nodes[i].Key);
            if (!found)
                continue;
            const std::vector<AbilityPart> fitting = Offered(*found, ability, schema);
            OfferParts(nodes[i], NameOfPart(found->Field, ability, nodes[i].Value, fitting), fitting);
            if (!fitting.empty())
                continue;
            const std::string note = nodes[i].Key + "!none";
            nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(++i),
                         NoteProperty(note, "Nothing to pick", std::string(found->Field.NoneFits)));
        }
    }

    static void OfferParts(PropertyNode& row, std::string current, const std::vector<AbilityPart>& fitting)
    {
        std::vector<std::string_view> names;
        for (const AbilityPart& part : fitting)
            names.push_back(part.Name);
        PropertyNode choice = OpenChoiceProperty({}, {}, std::move(names), current);
        row.Descriptor.Kind = choice.Descriptor.Kind;
        row.Descriptor.Choices = std::move(choice.Descriptor.Choices);
        row.Value = std::move(choice.Value);
    }

    ProjectVocabulary& Vocabulary;
};
} // namespace

std::unique_ptr<IDataSubtypeAuthoring> CreateAbilityDefinitionAuthoring(ProjectVocabulary& vocabulary)
{
    return std::make_unique<AbilityDefinitionAuthoring>(vocabulary);
}
