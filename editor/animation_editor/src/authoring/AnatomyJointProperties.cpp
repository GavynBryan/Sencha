#include "authoring/AnatomyJointProperties.h"

#include "authoring/AnatomyAuthoring.h"
#include "authoring/AnatomyChanges.h"
#include "authoring/AnatomyCharacter.h"
#include "authoring/AnatomyNames.h"
#include "authoring/AnatomyNumberEdits.h"

#include "properties/SettingProperties.h"

#include <math/Angle.h>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <utility>

namespace
{
constexpr std::string_view kTurn = "turn.";
constexpr double kMostDegrees = 180.0;
constexpr std::string_view kLean = "lean";
constexpr std::string_view kLeanAcross = "lean_across";

struct BendChoice
{
    std::string_view Text;
    AnatomyJointKind Kind;
    std::string_view Meaning;
};
constexpr std::array<BendChoice, 3> kBends{ {
    { "Stiff", AnatomyJointKind::Stiff, "Moves as one with what it hangs from." },
    { "Hinge", AnatomyJointKind::Hinge, "Bends one way, like a knee." },
    { "Cone", AnatomyJointKind::Cone, "Leans any way inside its cone and twists, like a shoulder." },
} };

// An angle of the joint, in degrees.
struct JointAngle
{
    std::string_view Key;
    std::string_view Label;
    bool (*Means)(const AnatomyJoint&); // something to such a joint
    float (*Read)(const AnatomyJoint&);
    void (*Set)(AnatomyJoint&, float);
    double Least;
    double Most;
};

bool IsCone(const AnatomyJoint& joint)
{
    return joint.Kind == AnatomyJointKind::Cone;
}

bool Turns(const AnatomyJoint& joint)
{
    return joint.Kind != AnatomyJointKind::Stiff;
}

bool IsOval(const AnatomyJoint& joint)
{
    return IsCone(joint) && !IsRound(joint);
}

template <float AnatomyJoint::* Limit>
float ReadLimit(const AnatomyJoint& joint)
{
    return joint.*Limit;
}

template <float AnatomyJoint::* Limit>
void SetLimit(AnatomyJoint& joint, float radians)
{
    SetJointLimit(joint, Limit, radians);
}

template <float AnatomyJoint::* Limit>
constexpr JointAngle LimitAngle(std::string_view key, std::string_view label, bool (*means)(const AnatomyJoint&),
                                double least, double most)
{
    return { key, label, means, ReadLimit<Limit>, SetLimit<Limit>, least, most };
}

constexpr std::array<JointAngle, 5> kAngles{ {
    // A cone's two widths are called by the way they lean.
    LimitAngle<&AnatomyJoint::Swing>(kLean, "", IsCone, 0.0, kMostDegrees),
    LimitAngle<&AnatomyJoint::SwingAcross>(kLeanAcross, "", IsCone, 0.0, kMostDegrees),
    { "oval", "Oval turned, degrees", IsOval, OvalTurnOf, SetOvalTurn, -kMostDegrees, kMostDegrees },
    LimitAngle<&AnatomyJoint::MinTurn>("min", "Turns back to, degrees", Turns, -kMostDegrees, 0.0),
    LimitAngle<&AnatomyJoint::MaxTurn>("max", "Turns on to, degrees", Turns, 0.0, kMostDegrees),
} };

AnatomyNumberChange AngleNumber(std::string_view key, std::string_view value)
{
    return [=](const AnatomyPart&) -> std::optional<AnatomyPartChange> {
        const auto angle = std::ranges::find(kAngles, key.substr(kTurn.size()), &JointAngle::Key);
        if (angle == kAngles.end())
            return std::nullopt;
        const std::optional<double> degrees = ParseNumber(value, angle->Least, angle->Most);
        if (!degrees)
            return std::nullopt;
        return [set = angle->Set, radians = ToRadians(static_cast<float>(*degrees))](AnatomyPart& changed) {
            set(changed.Joint, radians);
        };
    };
}

std::string LabelOf(const JointAngle& angle, const LeanNames& leans)
{
    if (angle.Key == kLean || angle.Key == kLeanAcross)
        return std::format("Leans {}, degrees each way", angle.Key == kLean ? leans.Toward : leans.Across);
    return std::string(angle.Label);
}

PropertyNode AngleNumbers(const AnatomyJoint& joint, const LeanNames& leans)
{
    PropertyNode numbers = GroupProperty("numbers.joint", "Numbers");
    numbers.Descriptor.Folded = true;
    for (const JointAngle& angle : kAngles)
        if (angle.Means(joint))
            numbers.Children.push_back(NumberProperty(std::string(kTurn) + std::string(angle.Key),
                                                      LabelOf(angle, leans), ToDegrees(angle.Read(joint)),
                                                      angle.Least, angle.Most, 1.0));
    return numbers;
}

PropertyNode Bending(AnatomyJointKind now)
{
    std::array<std::string_view, kBends.size()> texts{};
    std::ranges::transform(kBends, texts.begin(), &BendChoice::Text);
    const auto kind = std::ranges::find(kBends, now, &BendChoice::Kind);
    return ChoiceProperty("bends", "How it bends", texts, static_cast<std::size_t>(kind - kBends.begin()),
                          std::string(kind->Meaning));
}

constexpr std::string_view kNothing = "nothing";

// The parts one can hang from as somebody reads them, or as they are written where two read alike.
std::vector<std::string> HolderTexts(const AnatomyData& body)
{
    std::vector<std::string> texts;
    for (const AnatomyPart& part : body.Parts)
        texts.push_back(SpokenPartName(part.Name));
    const std::vector<std::string> spoken = texts;
    for (std::size_t part = 0; part < texts.size(); ++part)
        if (std::ranges::count(spoken, spoken[part]) > 1)
            texts[part] = body.Parts[part].Name;
    return texts;
}
} // namespace

PropertyNode AnatomyJointProperties::Holder(std::size_t part) const
{
    const AnatomyData& body = Body.Reading().Body;
    const std::int16_t held = body.Parts[part].HangsFrom;
    const std::vector<std::string> texts = HolderTexts(body);
    std::vector<std::string_view> offered;
    std::size_t current = 0;
    for (std::size_t other = 0; other < texts.size(); ++other)
    {
        if (HangsUnder(body, other, part))
            continue;
        if (static_cast<std::int16_t>(other) == held)
            current = offered.size();
        offered.push_back(texts[other]);
    }
    if (held == kHangsFromNothing)
    {
        current = offered.size();
        offered.push_back(kNothing);
    }
    return ChoiceProperty("holder", "Hangs from", offered, current,
                          "Or drag the round end of its line onto another part.");
}

std::vector<PropertyNode> AnatomyJointProperties::Nodes() const
{
    const std::optional<std::size_t> picked = Body.PickedPart();
    if (!picked)
        return {};
    const AnatomyReading& reading = Body.Reading();
    const AnatomyPart& part = reading.Body.Parts[*picked];
    if (part.HangsFrom == kHangsFromNothing && LooseParts(reading.Body).size() == 1)
        return { NoteProperty("root", "How it bends", "It has no joint: everything else hangs from this part.") };
    std::vector<PropertyNode> nodes{ Holder(*picked) };
    if (part.HangsFrom == kHangsFromNothing)
        return nodes;
    if (reading.HangsAgainstSkeleton(Body.Character(), *picked))
        nodes.push_back(NoteProperty("disagrees", "", std::format("Its bone hangs elsewhere on the skeleton. That is "
                                                                  "fine: the {} goes by this.",
                                                                  SpokenPartName(part.Name))));
    nodes.push_back(Bending(part.Joint.Kind));
    if (part.Joint.Kind != AnatomyJointKind::Stiff)
    {
        const std::optional<std::uint16_t> bone = reading.Bones[*picked];
        nodes.push_back(AngleNumbers(part.Joint, bone ? LeanNamesOf(Body.Character().Bound[*bone].Rotation, part.Joint)
                                                      : LeanNames{}));
    }
    return nodes;
}

bool AnatomyJointProperties::BeginEdit(std::string_view key)
{
    return Body.PickedPart() && (!key.starts_with(kTurn) || Body.Editing.Begin());
}

PropertyEditResult AnatomyJointProperties::PreviewEdit(std::string_view key, std::string_view value)
{
    return key.starts_with(kTurn) ? PreviewAnatomyNumber(Body, AngleNumber(key, value)) : PropertyEditResult::Unchanged;
}

PropertyEditResult AnatomyJointProperties::CommitEdit(std::string_view key, std::string_view value)
{
    const std::optional<std::size_t> part = Body.PickedPart();
    if (!part)
        return PropertyEditResult::Gone;
    if (key == "bends")
        return BendAs(*part, value);
    if (key == "holder")
        return HangFrom(*part, value);
    return key.starts_with(kTurn) ? CommitAnatomyNumber(Body, AngleNumber(key, value)) : PropertyEditResult::Gone;
}

void AnatomyJointProperties::CancelEdit(std::string_view key)
{
    if (key.starts_with(kTurn))
        Body.Editing.Cancel();
}

PropertyEditResult AnatomyJointProperties::BendAs(std::size_t part, std::string_view kind)
{
    const auto chosen = std::ranges::find(kBends, kind, &BendChoice::Text);
    if (chosen == kBends.end())
        return PropertyEditResult::Refused;
    if (Body.Reading().Body.Parts[part].Joint.Kind == chosen->Kind)
        return PropertyEditResult::Unchanged;
    return Body.Editing.Step(BendPartAs(Body.Character(), Body.Reading(), part, chosen->Kind, Body.Sides))
             ? PropertyEditResult::Applied
             : PropertyEditResult::Refused;
}

PropertyEditResult AnatomyJointProperties::HangFrom(std::size_t part, std::string_view name)
{
    const AnatomyData& body = Body.Reading().Body;
    const std::vector<std::string> texts = HolderTexts(body);
    const auto holder = static_cast<std::size_t>(std::ranges::find(texts, name) - texts.begin());
    if (holder == texts.size() || HangsUnder(body, holder, part))
        return PropertyEditResult::Refused;
    return Body.Editing.Step(HangPart(Body.Character(), Body.Reading(), part, holder, Body.Sides))
             ? PropertyEditResult::Applied
             : PropertyEditResult::Refused;
}
